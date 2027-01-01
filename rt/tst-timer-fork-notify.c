/* A fork in a SIGEV_THREAD notification leaves the child a timer thread
   which serves the child's timers; notifications which have the same
   attributes run on that one thread, one after the other.
   Copyright (C) 2027 Free Software Foundation, Inc.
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

#include <pthread.h>
#include <signal.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include <support/check.h>

#ifndef __GNU__
/* On Linux each notification has a thread of its own.  The order of two
   notifications is not defined there, so a fork in one of them cannot
   tell whether the child's timer thread was kept.  */
static int
do_test (void)
{
  return 77;
}
#else

static volatile pid_t grandchild;
static volatile int slow_in, slow_done;

static void
cb_slow (union sigval v)
{
  (void) v;
  __atomic_store_n (&slow_in, 1, __ATOMIC_SEQ_CST);
  struct timespec ts = { 0, 300000000 };
  nanosleep (&ts, NULL);
  __atomic_store_n (&slow_done, 1, __ATOMIC_SEQ_CST);
}

/* A second notification of the same attributes must not run while the
   first is still in cb_slow: the child has one timer thread, the one which
   called fork, not two threads using its node.  */
static void
cb_exit (union sigval v)
{
  (void) v;
  int overlap = (__atomic_load_n (&slow_in, __ATOMIC_SEQ_CST)
		 && !__atomic_load_n (&slow_done, __ATOMIC_SEQ_CST));
  _exit (overlap ? 1 : 0);
}

static void
cb_fork (union sigval v)
{
  (void) v;
  pid_t pid = fork ();
  if (pid == 0)
    {
      struct sigevent ev;
      struct itimerspec it = { { 0, 0 }, { 0, 10000000 } };
      timer_t t1, t2;

      memset (&ev, 0, sizeof ev);
      ev.sigev_notify = SIGEV_THREAD;
      ev.sigev_notify_function = cb_slow;
      if (timer_create (CLOCK_MONOTONIC, &ev, &t1) != 0)
	_exit (2);
      ev.sigev_notify_function = cb_exit;
      if (timer_create (CLOCK_MONOTONIC, &ev, &t2) != 0)
	_exit (2);
      if (timer_settime (t1, 0, &it, NULL) != 0)
	_exit (2);
      if (timer_settime (t2, 0, &it, NULL) != 0)
	_exit (2);
      return;
    }
  if (pid > 0)
    grandchild = pid;
}

/* A thread which has nothing to do with timers can have the number of a
   timer thread which ended: the child of its fork must not take itself for
   that timer thread.  */
static pthread_t ended_thread;
static volatile int ended_ready;
static volatile int try_done;
static volatile int try_matched;
static volatile int reuse_fired;
static volatile int reuse_result;

static void
cb_ending (union sigval v)
{
  (void) v;
  ended_thread = pthread_self ();
  __atomic_store_n (&ended_ready, 1, __ATOMIC_SEQ_CST);
  pthread_exit (NULL);
}

static void
cb_reuse (union sigval v)
{
  (void) v;
  __atomic_store_n (&reuse_fired, 1, __ATOMIC_SEQ_CST);
}

/* Runs on an ordinary thread; in the child of its fork a timer with the
   attributes of the ended thread's timer must get a thread and fire.  */
static void *
try_thread (void *arg)
{
  (void) arg;
  if (pthread_equal (pthread_self (), ended_thread))
    {
      pid_t pid;

      __atomic_store_n (&try_matched, 1, __ATOMIC_SEQ_CST);
      pid = fork ();
      if (pid == 0)
	{
	  struct sigevent ev;
	  struct itimerspec it;
	  timer_t t;
	  int i;

	  memset (&ev, 0, sizeof ev);
	  ev.sigev_notify = SIGEV_THREAD;
	  ev.sigev_notify_function = cb_reuse;
	  if (timer_create (CLOCK_MONOTONIC, &ev, &t) != 0)
	    _exit (2);
	  memset (&it, 0, sizeof it);
	  it.it_value.tv_nsec = 10000000;
	  if (timer_settime (t, 0, &it, NULL) != 0)
	    _exit (2);
	  for (i = 0; i < 3000; i++)
	    {
	      if (__atomic_load_n (&reuse_fired, __ATOMIC_SEQ_CST))
		_exit (0);
	      usleep (1000);
	    }
	  _exit (1);
	}
      if (pid > 0)
	{
	  int st;

	  if (waitpid (pid, &st, 0) == pid
	      && WIFEXITED (st) && WEXITSTATUS (st) == 0)
	    __atomic_store_n (&reuse_result, 1, __ATOMIC_SEQ_CST);
	  else
	    __atomic_store_n (&reuse_result, 2, __ATOMIC_SEQ_CST);
	}
      else
	__atomic_store_n (&reuse_result, 2, __ATOMIC_SEQ_CST);
    }
  __atomic_store_n (&try_done, 1, __ATOMIC_SEQ_CST);
  return NULL;
}

static int
reused (void)
{
  struct sigevent ev;
  struct itimerspec it;
  timer_t t;
  int i, j;

  memset (&ev, 0, sizeof ev);
  ev.sigev_notify = SIGEV_THREAD;
  ev.sigev_notify_function = cb_ending;
  if (timer_create (CLOCK_MONOTONIC, &ev, &t) != 0)
    return 1;
  memset (&it, 0, sizeof it);
  it.it_value.tv_nsec = 10000000;
  if (timer_settime (t, 0, &it, NULL) != 0)
    return 1;
  for (i = 0; i < 3000; i++)
    {
      if (__atomic_load_n (&ended_ready, __ATOMIC_SEQ_CST))
	break;
      usleep (1000);
    }
  if (!__atomic_load_n (&ended_ready, __ATOMIC_SEQ_CST))
    return 1;
  if (timer_delete (t) != 0)
    return 1;

  /* Create ordinary threads until one has the number the ended timer
     thread had.  */
  for (i = 0; i < 500; i++)
    {
      pthread_t th;

      __atomic_store_n (&try_done, 0, __ATOMIC_SEQ_CST);
      __atomic_store_n (&try_matched, 0, __ATOMIC_SEQ_CST);
      if (pthread_create (&th, NULL, try_thread, NULL) != 0)
	return 1;
      pthread_detach (th);
      for (j = 0; j < 3000; j++)
	{
	  if (__atomic_load_n (&try_done, __ATOMIC_SEQ_CST))
	    break;
	  usleep (1000);
	}
      if (__atomic_load_n (&try_matched, __ATOMIC_SEQ_CST))
	return __atomic_load_n (&reuse_result, __ATOMIC_SEQ_CST) == 1 ? 0 : 1;
    }
  return 1;
}

static int
child (void)
{
  struct sigevent ev;
  struct itimerspec it;
  timer_t t;
  int st, waited = 0;

  memset (&ev, 0, sizeof ev);
  ev.sigev_notify = SIGEV_THREAD;
  ev.sigev_notify_function = cb_fork;
  if (timer_create (CLOCK_MONOTONIC, &ev, &t) != 0)
    return 1;
  memset (&it, 0, sizeof it);
  it.it_value.tv_nsec = 50000000;
  if (timer_settime (t, 0, &it, NULL) != 0)
    return 1;

  /* The forked child is a child of this process; it exits 0 when its own
     timer fired without two notifications at once.  */
  while (waited < 3000)
    {
      if (waitpid (-1, &st, WNOHANG) > 0)
	return (WIFEXITED (st) && WEXITSTATUS (st) == 0) ? 0 : 1;
      usleep (1000);
      waited++;
    }
  if (grandchild > 0)
    kill (grandchild, SIGKILL);
  waitpid (-1, &st, 0);
  return 1;
}

static int
do_test (void)
{
  pid_t pid;
  int st, waited = 0;

  pid = fork ();
  TEST_VERIFY_EXIT (pid >= 0);
  if (pid == 0)
    _exit (child ());

  while (waited < 5000)
    {
      if (waitpid (pid, &st, WNOHANG) == pid)
	{
	  TEST_VERIFY (WIFEXITED (st) && WEXITSTATUS (st) == 0);
	  break;
	}
      usleep (1000);
      waited++;
    }
  if (waited >= 5000)
    {
      kill (pid, SIGKILL);
      waitpid (pid, &st, 0);
      FAIL ("the timer in the forked child did not fire");
    }

  /* Second case: a thread with the number of an ended timer thread.  */
  pid = fork ();
  TEST_VERIFY_EXIT (pid >= 0);
  if (pid == 0)
    _exit (reused ());

  waited = 0;
  while (waited < 5000)
    {
      if (waitpid (pid, &st, WNOHANG) == pid)
	{
	  TEST_VERIFY (WIFEXITED (st) && WEXITSTATUS (st) == 0);
	  break;
	}
      usleep (1000);
      waited++;
    }
  if (waited >= 5000)
    {
      kill (pid, SIGKILL);
      waitpid (pid, &st, 0);
      FAIL ("the timer in the child of a thread with the number of an ended"
	    " timer thread did not fire");
    }
  return 0;
}
#endif

#include <support/test-driver.c>
