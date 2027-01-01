/* A timer_create which fails gives its slot back once.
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
  timer_t bad;

  memset (&ev, 0, sizeof ev);
  ev.sigev_notify = 999;
  errno = 0;
  TEST_COMPARE (timer_create (CLOCK_REALTIME, &ev, &bad), -1);
  TEST_COMPARE (errno, EINVAL);

  /* The slot of the failed timer is on the free list once: no two of the
     timers made now can be the same.  */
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
