/* timer_settime on a deleted timer id gives no reference and keeps the free
   list sound.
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
#include <string.h>
#include <time.h>

#include <support/check.h>

#define TIMERS 300

static timer_t ids[TIMERS];

static int
do_test (void)
{
  struct sigevent ev;
  timer_t t;
  struct itimerspec it, cur;

  memset (&ev, 0, sizeof ev);
  ev.sigev_notify = SIGEV_NONE;
  TEST_COMPARE (timer_create (CLOCK_MONOTONIC, &ev, &t), 0);
  TEST_COMPARE (timer_delete (t), 0);

  memset (&it, 0, sizeof it);
  errno = 0;
  TEST_COMPARE (timer_settime (t, 0, &it, NULL), -1);
  TEST_COMPARE (errno, EINVAL);

  errno = 0;
  TEST_COMPARE (timer_gettime (t, &cur), -1);
  TEST_COMPARE (errno, EINVAL);

  errno = 0;
  TEST_COMPARE (timer_getoverrun (t), -1);
  TEST_COMPARE (errno, EINVAL);

  /* The deleted timer's slot is on the free list once.  */
  int n;
  for (n = 0; n < TIMERS; n++)
    {
      struct sigevent e;
      memset (&e, 0, sizeof e);
      e.sigev_notify = SIGEV_NONE;
      if (timer_create (CLOCK_MONOTONIC, &e, &ids[n]) != 0)
	break;
    }
  TEST_VERIFY (n > 0);
  for (int i = 0; i < n; i++)
    for (int j = i + 1; j < n; j++)
      if (ids[i] == ids[j])
	FAIL ("timer %d and %d are the same slot", i, j);

  return 0;
}

#include <support/test-driver.c>
