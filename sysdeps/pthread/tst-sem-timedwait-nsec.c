/* The nanoseconds field sem_timedwait and sem_clockwait accept.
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

/* sem_timedwait and sem_clockwait have to fail with EINVAL if the
   nanoseconds are negative or no less than a second.  */

#define _GNU_SOURCE 1
#include <errno.h>
#include <semaphore.h>
#include <time.h>

#include <support/check.h>

static void
check_invalid (sem_t *sem, clockid_t clk, const struct timespec *valid)
{
  struct timespec ts;

  ts = *valid;
  ts.tv_nsec = -3;
  errno = 0;
  TEST_COMPARE (sem_timedwait (sem, &ts), -1);
  TEST_COMPARE (errno, EINVAL);
  errno = 0;
  TEST_COMPARE (sem_clockwait (sem, clk, &ts), -1);
  TEST_COMPARE (errno, EINVAL);

  ts = *valid;
  ts.tv_nsec = 1000000000;
  errno = 0;
  TEST_COMPARE (sem_timedwait (sem, &ts), -1);
  TEST_COMPARE (errno, EINVAL);
  errno = 0;
  TEST_COMPARE (sem_clockwait (sem, clk, &ts), -1);
  TEST_COMPARE (errno, EINVAL);

  /* The largest valid value is fine and the wait times out.  */
  ts = *valid;
  ts.tv_nsec = 999999999;
  errno = 0;
  TEST_COMPARE (sem_timedwait (sem, &ts), -1);
  TEST_COMPARE (errno, ETIMEDOUT);
}

static int
do_test (void)
{
  sem_t sem;
  struct timespec now;

  TEST_COMPARE (sem_init (&sem, 0, 0), 0);
  TEST_COMPARE (clock_gettime (CLOCK_REALTIME, &now), 0);
  check_invalid (&sem, CLOCK_REALTIME, &now);
  TEST_COMPARE (clock_gettime (CLOCK_MONOTONIC, &now), 0);
  check_invalid (&sem, CLOCK_MONOTONIC, &now);

  /* Such a time is refused even if the call would not have to wait.  */
  TEST_COMPARE (sem_post (&sem), 0);
  now.tv_nsec = -3;
  errno = 0;
  TEST_COMPARE (sem_timedwait (&sem, &now), -1);
  TEST_COMPARE (errno, EINVAL);
  /* The semaphore has not been taken.  */
  TEST_COMPARE (sem_trywait (&sem), 0);

  TEST_COMPARE (sem_destroy (&sem), 0);
  return 0;
}

#include <support/test-driver.c>
