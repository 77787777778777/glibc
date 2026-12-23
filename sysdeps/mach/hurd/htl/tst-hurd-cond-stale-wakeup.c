/* A wait of pthread_hurd_cond_timedwait_np which ends just as a signal or a
   cancellation arrives must take the wakeup message with it.  Left in the
   thread's port, the message is taken by the next operation which blocks
   there: read and write locks and condition waits then fail an assertion, and
   a barrier lets the thread through early.
   Copyright (C) 2026 Free Software Foundation, Inc.
   This file is part of the GNU C Library.

   The GNU C Library is free software; you can redistribute it and/or
   modify it under the terms of the GNU Lesser General Public
   License as published by the Free Software Foundation; either
   version 2.1 of the License, or (at your option) any later version.

   The GNU C Library is distributed in the hope that it will be useful,
   but WITHOUT ANY WARRANTY; without even the implied warranty of
   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
   Lesser General Public License for more details.

   You should have received a copy of the GNU Lesser General Public
   License along with the GNU C Library; if not, see
   <https://www.gnu.org/licenses/>.  */

#include <errno.h>
#include <hurd.h>
#include <mach.h>
#include <pthread.h>
#include <semaphore.h>
#include <stdbool.h>
#include <stdio.h>
#include <time.h>
#include <unistd.h>
#include <array_length.h>
#include <support/check.h>
#include <support/xthread.h>
#include <support/xtime.h>
#include <support/xunistd.h>

enum { rounds = 100 };

static pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cond = PTHREAD_COND_INITIALIZER;
static pthread_cond_t cond2 = PTHREAD_COND_INITIALIZER;
static pthread_rwlock_t rwlock = PTHREAD_RWLOCK_INITIALIZER;
static pthread_barrier_t barrier;

/* The threads meet on semaphores, which do not block on the wakeup port.  */
static sem_t arm, signalled, go, ready, done, cancel_done;

static struct timespec target;
static bool flag;

static void
sem_down (sem_t *sem)
{
  while (sem_wait (sem) != 0)
    TEST_COMPARE (errno, EINTR);
}

static void
sem_up (sem_t *sem)
{
  TEST_COMPARE (sem_post (sem), 0);
}

static struct timespec
offset_ms (struct timespec t, int ms)
{
  t.tv_nsec += ms * 1000000L;
  while (t.tv_nsec >= 1000000000L)
    {
      t.tv_nsec -= 1000000000L;
      ++t.tv_sec;
    }
  while (t.tv_nsec < 0)
    {
      t.tv_nsec += 1000000000L;
      --t.tv_sec;
    }
  return t;
}

static void
sleep_until (const struct timespec *t)
{
  int e;
  do
    e = clock_nanosleep (CLOCK_REALTIME, TIMER_ABSTIME, t, NULL);
  while (e == EINTR);
  TEST_COMPARE (e, 0);
}

/* A moment from 30 ms before to 10 ms after DEADLINE, so that the waking and
   the end of the wait fall together in many of the rounds.  */
static struct timespec
around (struct timespec deadline, int round)
{
  return offset_ms (deadline, round * 7 % 41 - 30);
}

static void *
signaller (void *arg)
{
  while (true)
    {
      sem_down (&arm);
      sleep_until (&target);
      xpthread_cond_signal (&cond);
      sem_up (&signalled);
    }
  return NULL;
}

/* The timed wait which may leave its wakeup behind.  */
static void
timed_wait (int round)
{
  struct timespec deadline = offset_ms (xclock_now (CLOCK_REALTIME), 40);
  target = around (deadline, round);
  sem_up (&arm);
  xpthread_mutex_lock (&mutex);
  int e = pthread_hurd_cond_timedwait_np (&cond, &mutex, &deadline);
  TEST_VERIFY (e == 0 || e == ETIMEDOUT);
  xpthread_mutex_unlock (&mutex);
  sem_down (&signalled);
}

/* Holds the write lock for 100 ms, long enough that the thread which has just
   waited has to block for it.  */
static void *
holder (void *arg)
{
  while (true)
    {
      sem_down (&go);
      xpthread_rwlock_wrlock (&rwlock);
      sem_up (&ready);
      usleep (100 * 1000);
      xpthread_rwlock_unlock (&rwlock);
      sem_up (&done);
    }
  return NULL;
}

static void
lock_after_wait (bool write)
{
  xpthread_create (NULL, holder, NULL);
  for (int i = 0; i < rounds; ++i)
    {
      sem_up (&go);
      sem_down (&ready);
      timed_wait (i);
      if (write)
	xpthread_rwlock_wrlock (&rwlock);
      else
	xpthread_rwlock_rdlock (&rwlock);
      xpthread_rwlock_unlock (&rwlock);
      sem_down (&done);
    }
}

static void
read_lock (void)
{
  lock_after_wait (false);
}

static void
write_lock (void)
{
  lock_after_wait (true);
}

static void *
partner (void *arg)
{
  while (true)
    {
      sem_down (&go);
      usleep (100 * 1000);
      __atomic_store_n (&flag, true, __ATOMIC_RELEASE);
      xpthread_barrier_wait (&barrier);
      sem_up (&done);
    }
  return NULL;
}

static void
barrier_wait (void)
{
  xpthread_barrier_init (&barrier, NULL, 2);
  xpthread_create (NULL, partner, NULL);
  for (int i = 0; i < rounds; ++i)
    {
      timed_wait (i);
      __atomic_store_n (&flag, false, __ATOMIC_RELEASE);
      sem_up (&go);
      xpthread_barrier_wait (&barrier);
      if (!__atomic_load_n (&flag, __ATOMIC_ACQUIRE))
	FAIL_EXIT1 ("round %d: passed the barrier before the other thread", i);
      sem_down (&done);
    }
}

static void *
setter (void *arg)
{
  while (true)
    {
      sem_down (&go);
      usleep (100 * 1000);
      xpthread_mutex_lock (&mutex);
      flag = true;
      xpthread_cond_signal (&cond2);
      xpthread_mutex_unlock (&mutex);
      sem_up (&done);
    }
  return NULL;
}

static void
condition_wait (void)
{
  xpthread_create (NULL, setter, NULL);
  for (int i = 0; i < rounds; ++i)
    {
      timed_wait (i);
      xpthread_mutex_lock (&mutex);
      flag = false;
      sem_up (&go);
      while (!flag)
	xpthread_cond_wait (&cond2, &mutex);
      xpthread_mutex_unlock (&mutex);
      sem_down (&done);
    }
}

static struct timespec waiter_deadline;
static mach_port_t waiter_port;

static void *
cancelled_waiter (void *arg)
{
  bool timed = *(bool *) arg;
  waiter_port = mach_thread_self ();
  waiter_deadline = offset_ms (xclock_now (CLOCK_REALTIME), 40);
  sem_up (&arm);
  xpthread_mutex_lock (&mutex);
  if (timed)
    {
      int e = pthread_hurd_cond_timedwait_np (&cond, &mutex, &waiter_deadline);
      TEST_VERIFY (e == 0 || e == ETIMEDOUT || e == EINTR);
    }
  else
    /* Nothing signals: only the cancellation can end this wait.  */
    TEST_COMPARE (pthread_hurd_cond_wait_np (&cond, &mutex), 1);
  xpthread_mutex_unlock (&mutex);

  /* The next block of this thread.  */
  xpthread_rwlock_rdlock (&rwlock);
  xpthread_rwlock_unlock (&rwlock);

  /* sem_wait is a cancellation point: a thread which ended in it would leave
     the post behind for a later round.  */
  TEST_COMPARE (pthread_setcancelstate (PTHREAD_CANCEL_DISABLE, NULL), 0);
  sem_down (&cancel_done);
  TEST_COMPARE (pthread_setcancelstate (PTHREAD_CANCEL_ENABLE, NULL), 0);
  pthread_testcancel ();
  return NULL;
}

/* A cancellation which arrives together with the end of a timed wait, by
   pthread_cancel and by hurd_thread_cancel in turn, and pthread_cancel of a
   wait without a time limit.  None of them may hang.  */
static void
cancel_wait (void)
{
  xpthread_create (NULL, holder, NULL);
  for (int i = 0; i < rounds; ++i)
    {
      sem_up (&go);
      sem_down (&ready);
      enum { by_pthread, by_hurd, untimed } how = i % 3;
      bool timed = how != untimed;
      pthread_t t = xpthread_create (NULL, cancelled_waiter, &timed);
      sem_down (&arm);
      struct timespec when = around (waiter_deadline, i / 3);
      sleep_until (&when);
      if (how == by_hurd)
	TEST_COMPARE (hurd_thread_cancel (waiter_port), 0);
      else
	xpthread_cancel (t);
      sem_up (&cancel_done);
      void *result = xpthread_join (t);
      TEST_VERIFY (result == (how == by_hurd ? NULL : PTHREAD_CANCELED));
      TEST_COMPARE (mach_port_deallocate (mach_task_self (), waiter_port), 0);
      sem_down (&done);
    }
}

static const struct
{
  const char *name;
  void (*run) (void);
  bool signalled;
} cases[] =
  {
    { "read lock", read_lock, true },
    { "write lock", write_lock, true },
    { "barrier", barrier_wait, true },
    { "condition wait", condition_wait, true },
    { "cancellation", cancel_wait, false },
  };

static int
do_test (void)
{
  for (size_t i = 0; i < array_length (cases); ++i)
    {
      pid_t pid = xfork ();
      if (pid == 0)
	{
	  sem_t *const sems[] = { &arm, &signalled, &go, &ready, &done,
				  &cancel_done };
	  for (size_t j = 0; j < array_length (sems); ++j)
	    TEST_COMPARE (sem_init (sems[j], 0, 0), 0);
	  if (cases[i].signalled)
	    xpthread_create (NULL, signaller, NULL);
	  cases[i].run ();
	  _exit (0);
	}
      int status;
      xwaitpid (pid, &status, 0);
      printf ("%s: status %#x\n", cases[i].name, status);
      TEST_COMPARE (status, 0);
    }
  return 0;
}

#define TIMEOUT 200
#include <support/test-driver.c>
