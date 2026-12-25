/* A wait with a deadline far off, ended by another thread, must say so.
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
#include <support/xthread.h>
#include <support/xtime.h>

static pthread_mutex_t held = PTHREAD_MUTEX_INITIALIZER;
static sem_t sem, taken;

/* Post SEM and then give HELD back, each while the main thread waits.  */
static void *
other (void *arg)
{
  xpthread_mutex_lock (&held);
  TEST_COMPARE (sem_post (&taken), 0);
  sleep (1);
  TEST_COMPARE (sem_post (&sem), 0);
  sleep (1);
  xpthread_mutex_unlock (&held);
  return arg;
}

static int
do_test (void)
{
  /* Past 32 bits of ticks, past INT_MAX milliseconds, past 32 bits of
     milliseconds.  */
  static const long int deadlines[] = { 42950, 30 * 86400, 60 * 86400 };

  TEST_COMPARE (sem_init (&sem, 0, 0), 0);
  TEST_COMPARE (sem_init (&taken, 0, 0), 0);

  for (int i = 0; i < 3; i++)
    {
      pthread_t thread = xpthread_create (NULL, other, NULL);
      struct timespec at;

      TEST_COMPARE (sem_wait (&taken), 0);
      xclock_gettime (CLOCK_REALTIME, &at);
      at.tv_sec += deadlines[i];

      if (sem_timedwait (&sem, &at) != 0)
	{
	  FAIL ("sem_timedwait, %ld s: %m", deadlines[i]);
	  TEST_COMPARE (sem_wait (&sem), 0);
	}

      int err = pthread_mutex_timedlock (&held, &at);
      TEST_COMPARE (err, 0);
      if (err == 0)
	xpthread_mutex_unlock (&held);
      xpthread_join (thread);
    }

  return 0;
}

#include <support/test-driver.c>
