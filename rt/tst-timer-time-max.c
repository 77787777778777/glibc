/* A timer armed for the largest time does not expire at once because the
   addition of the time now overflowed.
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

#include <errno.h>
#include <signal.h>
#include <stdint.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <support/check.h>

static int
do_test (void)
{
  timer_t t;
  struct sigevent ev;
  struct itimerspec it, cur;

  if (sizeof (time_t) < 8)
    return 77;

  memset (&ev, 0, sizeof ev);
  ev.sigev_notify = SIGEV_NONE;
  TEST_COMPARE (timer_create (CLOCK_MONOTONIC, &ev, &t), 0);

  memset (&it, 0, sizeof it);
  it.it_value.tv_sec = (time_t) ((((uintmax_t) 1) << 63) - 1);
  TEST_COMPARE (timer_settime (t, 0, &it, NULL), 0);

  memset (&cur, 0, sizeof cur);
  TEST_COMPARE (timer_gettime (t, &cur), 0);
  TEST_VERIFY (cur.it_value.tv_sec > 1000000000);

  usleep (100000);
  memset (&cur, 0, sizeof cur);
  TEST_COMPARE (timer_gettime (t, &cur), 0);
  TEST_VERIFY (cur.it_value.tv_sec > 1000000000);

  return 0;
}

#include <support/test-driver.c>
