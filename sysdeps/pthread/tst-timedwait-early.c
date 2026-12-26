/* A timed wait must not report ETIMEDOUT before its time.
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
#include <support/check.h>
#include <support/timespec.h>
#include <support/xthread.h>
#include <support/xtime.h>

#define ROUNDS 50

static struct timespec
from_now (long int ns)
{
  struct timespec now;

  xclock_gettime (CLOCK_REALTIME, &now);
  return timespec_add (now, make_timespec (0, ns));
}

static int
do_test (void)
{
  /* Neither is a whole number of milliseconds.  */
  static const long int delays[] = { 900000, 10900000 };
  pthread_mutex_t held = PTHREAD_MUTEX_INITIALIZER;
  sem_t sem;

  TEST_COMPARE (sem_init (&sem, 0, 0), 0);
  xpthread_mutex_lock (&held);

  for (int i = 0; i < ROUNDS; i++)
    for (int j = 0; j < 2; j++)
      {
	struct timespec at = from_now (delays[j]);

	TEST_COMPARE (sem_timedwait (&sem, &at), -1);
	TEST_COMPARE (errno, ETIMEDOUT);
	TEST_TIMESPEC_NOW_OR_AFTER (CLOCK_REALTIME, at);

	at = from_now (delays[j]);
	TEST_COMPARE (pthread_mutex_timedlock (&held, &at), ETIMEDOUT);
	TEST_TIMESPEC_NOW_OR_AFTER (CLOCK_REALTIME, at);
      }

  xpthread_mutex_unlock (&held);
  return 0;
}

#include <support/test-driver.c>
