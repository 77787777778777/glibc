/* timer_create refuses a signal number which does not exist.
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

#include <array_length.h>
#include <errno.h>
#include <signal.h>
#include <time.h>
#include <support/check.h>

static int
do_test (void)
{
  const int bad[] = { -1, 0, NSIG, NSIG + 1 };
  for (int i = 0; i < array_length (bad); ++i)
    {
      struct sigevent ev = { .sigev_notify = SIGEV_SIGNAL,
			     .sigev_signo = bad[i] };
      timer_t timer;
      errno = 0;
      TEST_COMPARE (timer_create (CLOCK_REALTIME, &ev, &timer), -1);
      TEST_COMPARE (errno, EINVAL);
    }
  return 0;
}

#include <support/test-driver.c>
