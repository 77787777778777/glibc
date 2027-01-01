/* A timer made after another was deleted shows no overruns of the slot's
   former owner.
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

#include <signal.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <support/check.h>

#define TIMERS 300

static timer_t ids[TIMERS];
static timer_t b_global;
static volatile int seen_overrun = -1;
static volatile int disarmed;

static void
cb_slow (union sigval v)
{
  (void) v;
  struct timespec ts = { 0, 300000000 };
  nanosleep (&ts, NULL);
}

/* The slow notification above keeps the timer thread from serving the
   periodic timer, which falls behind and counts overruns.  Wait for its
   notification with a count, read the count and disarm the timer there, so
   the count stays in the slot when the timer is deleted.  */
static void
cb_b (union sigval v)
{
  (void) v;
  int ov = timer_getoverrun (b_global);
  if (ov > 0 && !disarmed)
    {
      seen_overrun = ov;
      struct itimerspec zero;
      memset (&zero, 0, sizeof zero);
      if (timer_settime (b_global, 0, &zero, NULL) == 0)
	disarmed = 1;
    }
}

static int
do_test (void)
{
  struct sigevent eva, evb;
  timer_t a, b;
  struct itimerspec it;
  struct timespec ts = { 0, 800000000 };

  memset (&eva, 0, sizeof eva);
  eva.sigev_notify = SIGEV_THREAD;
  eva.sigev_notify_function = cb_slow;
  memset (&evb, 0, sizeof evb);
  evb.sigev_notify = SIGEV_THREAD;
  evb.sigev_notify_function = cb_b;
  TEST_COMPARE (timer_create (CLOCK_MONOTONIC, &eva, &a), 0);
  TEST_COMPARE (timer_create (CLOCK_MONOTONIC, &evb, &b), 0);
  b_global = b;

  memset (&it, 0, sizeof it);
  it.it_value.tv_nsec = 10000000;
  TEST_COMPARE (timer_settime (a, 0, &it, NULL), 0);
  it.it_interval.tv_nsec = 10000000;
  TEST_COMPARE (timer_settime (b, 0, &it, NULL), 0);
  nanosleep (&ts, NULL);

#ifdef __GNU__
  /* Both timers have the same thread in this implementation, so the one
     behind cb_slow has overruns.  */
  TEST_VERIFY (disarmed);
  TEST_VERIFY (seen_overrun > 0);
#endif

  memset (&it, 0, sizeof it);
  TEST_COMPARE (timer_settime (b, 0, &it, NULL), 0);
  TEST_COMPARE (timer_delete (b), 0);

  /* None of the timers made now has been behind any expiry.  */
  int n;
  for (n = 0; n < TIMERS; n++)
    {
      struct sigevent e;
      memset (&e, 0, sizeof e);
      e.sigev_notify = SIGEV_NONE;
      if (timer_create (CLOCK_MONOTONIC, &e, &ids[n]) != 0)
	break;
      TEST_COMPARE (timer_getoverrun (ids[n]), 0);
    }
  TEST_VERIFY (n > 0);
  return 0;
}

#include <support/test-driver.c>
