/* A timed lock of a robust mutex must wait until its deadline.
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
#include <semaphore.h>
#include <time.h>
#include <unistd.h>
#include <support/check.h>
#include <support/timespec.h>
#include <support/xthread.h>
#include <support/xtime.h>

static pthread_mutex_t held;
static sem_t taken;

static void *
other (void *arg)
{
  xpthread_mutex_lock (&held);
  TEST_COMPARE (sem_post (&taken), 0);
  usleep (500000);
  xpthread_mutex_unlock (&held);
  return arg;
}

static int
do_test (void)
{
  pthread_mutexattr_t attr;
  struct timespec at;

  xpthread_mutexattr_init (&attr);
  xpthread_mutexattr_setrobust (&attr, PTHREAD_MUTEX_ROBUST);
  xpthread_mutex_init (&held, &attr);
  TEST_COMPARE (sem_init (&taken, 0, 0), 0);

  pthread_t thread = xpthread_create (NULL, other, NULL);
  TEST_COMPARE (sem_wait (&taken), 0);

  /* The owner gives it back long before the deadline.  */
  xclock_gettime (CLOCK_REALTIME, &at);
  at.tv_sec += 5;
  int err = pthread_mutex_timedlock (&held, &at);
  TEST_COMPARE (err, 0);
  if (err == 0)
    {
      /* A deadline which passes while the mutex is held is still kept.  */
      struct timespec soon;

      xclock_gettime (CLOCK_REALTIME, &soon);
      soon = timespec_add (soon, make_timespec (0, 300000000));
      xpthread_join (thread);
      TEST_COMPARE (pthread_mutex_unlock (&held), 0);
      thread = xpthread_create (NULL, other, NULL);
      TEST_COMPARE (sem_wait (&taken), 0);
      TEST_COMPARE (pthread_mutex_timedlock (&held, &soon), ETIMEDOUT);
      TEST_TIMESPEC_NOW_OR_AFTER (CLOCK_REALTIME, soon);
    }
  xpthread_join (thread);
  return 0;
}

#include <support/test-driver.c>
