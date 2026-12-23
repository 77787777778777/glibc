/* timer_settime which returns the old value of an absolute timer.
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

/* Where timers live in the process, asking for the old value of a timer
   armed with TIMER_ABSTIME must not keep it from being reused once it is
   deleted.  */

#include <signal.h>
#include <time.h>

#include <support/check.h>
#include <support/xtime.h>

static int
do_test (void)
{
  struct sigevent ev = { .sigev_notify = SIGEV_NONE };

  /* More rounds than there is room for timers at once.  */
  for (int i = 0; i < 1000; ++i)
    {
      timer_t timer;
      TEST_VERIFY_EXIT (timer_create (CLOCK_REALTIME, &ev, &timer) == 0);

      struct itimerspec value = { };
      xclock_gettime (CLOCK_REALTIME, &value.it_value);
      value.it_value.tv_sec += 1000;

      struct itimerspec old;
      TEST_COMPARE (timer_settime (timer, TIMER_ABSTIME, &value, NULL), 0);
      TEST_COMPARE (timer_settime (timer, TIMER_ABSTIME, &value, &old), 0);
      TEST_COMPARE (timer_delete (timer), 0);
    }

  return 0;
}

#include <support/test-driver.c>
