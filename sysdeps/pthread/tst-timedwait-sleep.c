/* A sleep ends neither before its time nor, when a signal ends it, with the
   wrong remainder.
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
#include <signal.h>
#include <stdint.h>
#include <time.h>
#include <unistd.h>
#include <array_length.h>
#include <support/check.h>
#include <support/timespec.h>
#include <support/xsignal.h>
#include <support/xtime.h>

static void
on_alarm (int sig)
{
}

static int
do_test (void)
{
  /* Past 32 bits of ticks, past 32 bits of milliseconds, and the longest
     there is.  */
  static const time_t seconds[] =
    { 42950, 4294968, sizeof (time_t) == 8 ? INT64_MAX : INT32_MAX };
  struct sigaction sa = { .sa_handler = on_alarm };
  struct timespec at;

  xsigaction (SIGALRM, &sa, NULL);

  for (int i = 0; i < 50; i++)
    {
      struct timespec req = make_timespec (0, 900000 + i % 2 * 10000000);

      xclock_gettime (CLOCK_MONOTONIC, &at);
      at = timespec_add (at, req);
      TEST_COMPARE (nanosleep (&req, NULL), 0);
      TEST_TIMESPEC_NOW_OR_AFTER (CLOCK_MONOTONIC, at);
    }

  for (int i = 0; i < array_length (seconds); i++)
    {
      struct timespec req = make_timespec (seconds[i], 0), rem = { 0, 0 };

      alarm (2);
      TEST_COMPARE (nanosleep (&req, &rem), -1);
      TEST_COMPARE (errno, EINTR);
      alarm (0);
      /* Linux itself counts no further than some centuries.  */
      if (i < 2)
	{
	  TEST_VERIFY (rem.tv_sec >= seconds[i] - 10);
	  TEST_VERIFY (rem.tv_sec < seconds[i] - 1);
	}
    }

  xclock_gettime (CLOCK_MONOTONIC, &at);
  at.tv_sec += 42950;
  alarm (2);
  TEST_COMPARE (clock_nanosleep (CLOCK_MONOTONIC, TIMER_ABSTIME, &at, NULL),
		EINTR);
  alarm (0);
  at.tv_sec -= 42950;
  TEST_COMPARE (clock_nanosleep (CLOCK_MONOTONIC, TIMER_ABSTIME, &at, NULL),
		0);

  return 0;
}

#include <support/test-driver.c>
