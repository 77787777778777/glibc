/* A timed wait ends at its time although signals keep arriving.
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
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <sys/time.h>
#include <time.h>

#include <support/check.h>
#include <support/xsignal.h>
#include <support/xthread.h>
#include <support/xtime.h>

/* A signal each tenth of a second, against waits of one second.  The signals
   stop after five seconds, so that a wait which starts anew at each of them
   ends too, and is seen to be late.  */
static volatile sig_atomic_t signals;

static void
handler (int sig)
{
  if (++signals == 50)
    {
      struct itimerval off = { { 0, 0 }, { 0, 0 } };
      setitimer (ITIMER_REAL, &off, NULL);
    }
}

static struct timespec
start_signals (struct timespec *abstime)
{
  struct itimerval tick = { { 0, 100000 }, { 0, 100000 } };
  struct timespec start;
  xclock_gettime (CLOCK_MONOTONIC, &start);
  xclock_gettime (CLOCK_REALTIME, abstime);
  abstime->tv_sec += 1;
  signals = 0;
  TEST_COMPARE (setitimer (ITIMER_REAL, &tick, NULL), 0);
  return start;
}

static void
ended (const char *what, int err, struct timespec start)
{
  struct itimerval off = { { 0, 0 }, { 0, 0 } };
  struct timespec end;
  xclock_gettime (CLOCK_MONOTONIC, &end);
  TEST_COMPARE (setitimer (ITIMER_REAL, &off, NULL), 0);
  double seconds = (end.tv_sec - start.tv_sec
		    + (end.tv_nsec - start.tv_nsec) / 1e9);
  printf ("info: %s ended after %.1f s and %d signals\n", what, seconds,
	  (int) signals);
  TEST_COMPARE (err, ETIMEDOUT);
  TEST_VERIFY (signals > 0);
  TEST_VERIFY (seconds < 3);
}

static pthread_rwlock_t rwlock = PTHREAD_RWLOCK_INITIALIZER;
static pthread_barrier_t barrier;

static void *
holds_the_lock (void *arg)
{
  xpthread_rwlock_wrlock (&rwlock);
  xpthread_barrier_wait (&barrier);
  xpthread_barrier_wait (&barrier);
  xpthread_rwlock_unlock (&rwlock);
  return NULL;
}

static int
do_test (void)
{
  struct sigaction sa = { .sa_handler = handler, .sa_flags = SA_RESTART };
  xsigaction (SIGALRM, &sa, NULL);

  /* The signals are for this thread.  */
  sigset_t alarm_only;
  sigemptyset (&alarm_only);
  sigaddset (&alarm_only, SIGALRM);
  xpthread_sigmask (SIG_BLOCK, &alarm_only, NULL);
  xpthread_barrier_init (&barrier, NULL, 2);
  pthread_t holder = xpthread_create (NULL, holds_the_lock, NULL);
  xpthread_barrier_wait (&barrier);
  xpthread_sigmask (SIG_UNBLOCK, &alarm_only, NULL);

  pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;
  pthread_cond_t cond = PTHREAD_COND_INITIALIZER;
  struct timespec abstime, start;

  xpthread_mutex_lock (&mutex);
  start = start_signals (&abstime);
  ended ("pthread_cond_timedwait",
	 pthread_cond_timedwait (&cond, &mutex, &abstime), start);
  xpthread_mutex_unlock (&mutex);

  start = start_signals (&abstime);
  ended ("pthread_rwlock_timedrdlock",
	 pthread_rwlock_timedrdlock (&rwlock, &abstime), start);

  start = start_signals (&abstime);
  ended ("pthread_rwlock_timedwrlock",
	 pthread_rwlock_timedwrlock (&rwlock, &abstime), start);

  xpthread_barrier_wait (&barrier);
  xpthread_join (holder);
  return 0;
}

/* A library which starts the waits anew takes six seconds for each.  */
#define TIMEOUT 60
#include <support/test-driver.c>
