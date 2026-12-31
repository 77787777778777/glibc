/* The old value timer_settime reports for a one-shot timer which already
   expired.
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

/* A timer without an interval which has expired has no time left.
   timer_gettime and timer_settime have to say zero then.  */

#include <signal.h>
#include <string.h>
#include <time.h>

#include <support/check.h>

static int
do_test (void)
{
  struct sigevent ev = { .sigev_notify = SIGEV_NONE };
  timer_t timer;
  struct itimerspec it = { 0 }, old, cur;
  struct timespec pause = { 0, 400000000 }, rem;

  TEST_VERIFY_EXIT (timer_create (CLOCK_REALTIME, &ev, &timer) == 0);

  it.it_value.tv_nsec = 100000000;
  TEST_COMPARE (timer_settime (timer, 0, &it, NULL), 0);
  TEST_COMPARE (nanosleep (&pause, &rem), 0);

  /* The timer expired and is disarmed.  */
  TEST_COMPARE (timer_gettime (timer, &cur), 0);
  TEST_COMPARE (cur.it_value.tv_sec, 0);
  TEST_COMPARE (cur.it_value.tv_nsec, 0);
  TEST_COMPARE (cur.it_interval.tv_sec, 0);
  TEST_COMPARE (cur.it_interval.tv_nsec, 0);

  /* So does the old value when it is armed again.  */
  memset (&old, 0x7f, sizeof old);
  TEST_COMPARE (timer_settime (timer, 0, &it, &old), 0);
  TEST_COMPARE (old.it_value.tv_sec, 0);
  TEST_COMPARE (old.it_value.tv_nsec, 0);
  TEST_COMPARE (old.it_interval.tv_sec, 0);
  TEST_COMPARE (old.it_interval.tv_nsec, 0);

  /* A time which has passed has no time left, also when the timer thread
     has not disarmed the timer yet: the old value is never negative.  */
  for (int i = 0; i < 1000; i++)
    {
      struct timespec past;
      struct itimerspec expired = { { 0, 0 }, { 0, 0 } };

      TEST_COMPARE (clock_gettime (CLOCK_REALTIME, &past), 0);
      expired.it_value = past;
      expired.it_value.tv_sec--;
      TEST_COMPARE (timer_settime (timer, TIMER_ABSTIME, &expired, NULL), 0);
      memset (&old, 0x7f, sizeof old);
      TEST_COMPARE (timer_settime (timer, 0, &it, &old), 0);
      TEST_COMPARE (old.it_value.tv_sec, 0);
      TEST_COMPARE (old.it_value.tv_nsec, 0);
    }

  TEST_COMPARE (timer_delete (timer), 0);
  return 0;
}

#include <support/test-driver.c>
