/* Test a robust mutex whose owner has ended.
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

/* The next thread that locks the mutex gets it with EOWNERDEAD, and it
   holds it like any other owner while it repairs the data: nobody else gets
   it before pthread_mutex_consistent and pthread_mutex_unlock.  When it
   ends, or unlocks the mutex without pthread_mutex_consistent, the others
   get to know it.  */

#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include <support/check.h>
#include <support/xthread.h>
#include <support/xtime.h>
#include <support/xunistd.h>

static pthread_mutex_t *mutex;

static void *
lock (void *arg)
{
  return (void *) (long) pthread_mutex_lock (mutex);
}

static void *
lock_and_unlock (void *arg)
{
  int err = pthread_mutex_lock (mutex);

  if (err == 0)
    TEST_COMPARE (pthread_mutex_unlock (mutex), 0);
  return (void *) (long) err;
}

/* What another thread gets that does not wait for the mutex.  */
static void *
try (void *arg)
{
  int err = pthread_mutex_trylock (mutex);

  if (err == 0)
    TEST_COMPARE (pthread_mutex_unlock (mutex), 0);
  return (void *) (long) err;
}

/* What another thread gets that waits for a tenth of a second.  */
static void *
wait_a_while (void *arg)
{
  struct timespec ts;
  int err;

  xclock_gettime (CLOCK_REALTIME, &ts);
  ts.tv_nsec += 100000000;
  if (ts.tv_nsec >= 1000000000)
    {
      ts.tv_sec++;
      ts.tv_nsec -= 1000000000;
    }
  err = pthread_mutex_timedlock (mutex, &ts);
  if (err == 0)
    TEST_COMPARE (pthread_mutex_unlock (mutex), 0);
  return (void *) (long) err;
}

/* The result of FUNCTION in a thread of its own, which has ended then.  */
static int
in_thread (void *(*function) (void *))
{
  return (long) xpthread_join (xpthread_create (NULL, function, NULL));
}

/* Make the mutex anew, and let its first owner end.  */
static void
owner_ends (int type, int pshared)
{
  pthread_mutexattr_t attr;

  xpthread_mutexattr_init (&attr);
  xpthread_mutexattr_setrobust (&attr, PTHREAD_MUTEX_ROBUST);
  xpthread_mutexattr_settype (&attr, type);
  xpthread_mutexattr_setpshared (&attr, pshared);
  xpthread_mutex_init (mutex, &attr);
  xpthread_mutexattr_destroy (&attr);

  if (pshared == PTHREAD_PROCESS_PRIVATE)
    TEST_COMPARE (in_thread (lock), 0);
  else
    {
      int status;
      pid_t pid = xfork ();

      if (pid == 0)
	_exit (pthread_mutex_lock (mutex));
      xwaitpid (pid, &status, 0);
      TEST_COMPARE (status, 0);
    }
}

static void
test_repaired (int type, int pshared)
{
  pthread_t waiter;

  owner_ends (type, pshared);
  TEST_COMPARE (pthread_mutex_lock (mutex), EOWNERDEAD);
  TEST_COMPARE (in_thread (try), EBUSY);
  TEST_COMPARE (in_thread (wait_a_while), ETIMEDOUT);
  if (type == PTHREAD_MUTEX_RECURSIVE)
    TEST_COMPARE (pthread_mutex_lock (mutex), 0);
  else if (type == PTHREAD_MUTEX_ERRORCHECK)
    TEST_COMPARE (pthread_mutex_lock (mutex), EDEADLK);

  waiter = xpthread_create (NULL, lock_and_unlock, NULL);
  usleep (50000);
  TEST_COMPARE (pthread_mutex_consistent (mutex), 0);
  TEST_COMPARE (pthread_mutex_consistent (mutex), EINVAL);
  TEST_COMPARE (in_thread (try), EBUSY);
  if (type == PTHREAD_MUTEX_RECURSIVE)
    {
      TEST_COMPARE (pthread_mutex_unlock (mutex), 0);
      TEST_COMPARE (in_thread (try), EBUSY);
    }
  TEST_COMPARE (pthread_mutex_unlock (mutex), 0);
  TEST_COMPARE ((long) xpthread_join (waiter), 0);

  TEST_COMPARE (in_thread (try), 0);
  TEST_COMPARE (pthread_mutex_destroy (mutex), 0);
}

static void
test_not_repaired (int type, int pshared)
{
  pthread_t waiter;

  /* The second owner ends as well.  It has the same number as the first
     one, in the C library of the Hurd.  */
  owner_ends (type, pshared);
  TEST_COMPARE (in_thread (lock), EOWNERDEAD);
  TEST_COMPARE (pthread_mutex_lock (mutex), EOWNERDEAD);

  waiter = xpthread_create (NULL, lock_and_unlock, NULL);
  usleep (50000);
  TEST_COMPARE (pthread_mutex_unlock (mutex), 0);
  TEST_COMPARE ((long) xpthread_join (waiter), ENOTRECOVERABLE);
  TEST_COMPARE (in_thread (try), ENOTRECOVERABLE);
  TEST_COMPARE (pthread_mutex_destroy (mutex), 0);
}

static int
do_test (void)
{
  static const int types[] =
    { PTHREAD_MUTEX_NORMAL, PTHREAD_MUTEX_RECURSIVE, PTHREAD_MUTEX_ERRORCHECK };
  static const char *const names[] =
    { "normal", "recursive", "error-checking" };

  mutex = xmmap (NULL, sizeof *mutex, PROT_READ | PROT_WRITE,
		 MAP_SHARED | MAP_ANONYMOUS, -1);
  for (int i = 0; i < 3; i++)
    for (int pshared = 0; pshared < 2; pshared++)
      {
	printf ("mutex: %s, of %s\n", names[i],
		pshared ? "two processes" : "one process");
	test_repaired (types[i], pshared ? PTHREAD_PROCESS_SHARED
			       : PTHREAD_PROCESS_PRIVATE);
	test_not_repaired (types[i], pshared ? PTHREAD_PROCESS_SHARED
				   : PTHREAD_PROCESS_PRIVATE);
      }
  return 0;
}

#include <support/test-driver.c>
