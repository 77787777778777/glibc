/* A timer with a very short interval which is overdue for a long time does
   not step through every missed expiry with the timer mutex held; and the
   next expiry of a periodic timer which was due in the past is computed
   from the same division as its missed expirations.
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
#include <stdio.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include <support/check.h>

#ifndef __GNU__
/* The timer thread of htl is the one the test overloads; on Linux a one
   nanosecond periodic timer would be handled by the kernel's own timers.  */
static int
do_test (void)
{
  return 77;
}
#else

/* A periodic timer which was due in the past: the missed expirations and
   the next expiry come from one division, whose remainder is longer than
   a second when the interval is.  CLOCK_MONOTONIC would not do: it starts
   with the system, which may have been up for less time than that.  */
static volatile int due;

static void
cb_due (union sigval v)
{
  (void) v;
  __atomic_store_n (&due, 1, __ATOMIC_SEQ_CST);
}

static int
overdue (void)
{
  timer_t t;
  struct sigevent ev;
  struct itimerspec it, got;
  struct timespec now;
  long long left;
  int i;

  memset (&ev, 0, sizeof ev);
  ev.sigev_notify = SIGEV_THREAD;
  ev.sigev_notify_function = cb_due;
  if (timer_create (CLOCK_REALTIME, &ev, &t) != 0)
    return 1;
  if (clock_gettime (CLOCK_REALTIME, &now) != 0)
    return 1;
  memset (&it, 0, sizeof it);
  it.it_value.tv_sec = now.tv_sec - 1005;
  it.it_value.tv_nsec = now.tv_nsec + 500000000;
  if (it.it_value.tv_nsec >= 1000000000)
    {
      ++it.it_value.tv_sec;
      it.it_value.tv_nsec -= 1000000000;
    }
  it.it_interval.tv_sec = 10;
  if (timer_settime (t, TIMER_ABSTIME, &it, NULL) != 0)
    return 1;

  for (i = 0; i < 300; i++)
    {
      if (__atomic_load_n (&due, __ATOMIC_SEQ_CST))
	break;
      usleep (10000);
    }
  if (!__atomic_load_n (&due, __ATOMIC_SEQ_CST))
    {
      printf ("the timer due in the past did not fire\n");
      return 1;
    }
  if (timer_gettime (t, &got) != 0)
    return 1;
  left = ((long long) got.it_value.tv_sec * 1000000000
	  + got.it_value.tv_nsec);
  if (got.it_value.tv_nsec < 0 || got.it_value.tv_nsec > 999999999
      || left < 5000000000LL || left > 5600000000LL)
    {
      printf ("next expiry: expected 5.5 s away, got %lld s %lld ns\n",
	      (long long) got.it_value.tv_sec,
	      (long long) got.it_value.tv_nsec);
      return 1;
    }
  if (timer_getoverrun (t) != 100)
    {
      printf ("overruns: expected 100, got %d\n", timer_getoverrun (t));
      return 1;
    }
  timer_delete (t);
  return 0;
}

/* A timer with an interval of one nanosecond which was due 1000 seconds
   ago.  Its thread has to find the next expiry without going through the
   expiries it missed: it holds the timer mutex meanwhile, and setting a
   timer needs that.  */
static int
many_missed (void)
{
  timer_t t;
  struct sigevent ev;
  struct itimerspec it;
  struct timespec now, a, b, wait = { 0, 100000000 };
  long ms;

  memset (&ev, 0, sizeof ev);
  ev.sigev_notify = SIGEV_NONE;
  if (timer_create (CLOCK_REALTIME, &ev, &t) != 0)
    return 1;
  if (clock_gettime (CLOCK_REALTIME, &now) != 0)
    return 1;
  memset (&it, 0, sizeof it);
  it.it_value.tv_sec = now.tv_sec - 1000;
  it.it_interval.tv_nsec = 1;
  if (timer_settime (t, TIMER_ABSTIME, &it, NULL) != 0)
    return 1;

  /* Let the thread see it.  */
  nanosleep (&wait, NULL);
  memset (&it, 0, sizeof it);
  clock_gettime (CLOCK_MONOTONIC, &a);
  if (timer_settime (t, 0, &it, NULL) != 0)
    return 1;
  clock_gettime (CLOCK_MONOTONIC, &b);
  ms = (b.tv_sec - a.tv_sec) * 1000 + (b.tv_nsec - a.tv_nsec) / 1000000;
  printf ("timer_settime took %ld ms\n", ms);
  return ms > 1000;
}

static int
do_test (void)
{
  pid_t pid = fork ();
  TEST_VERIFY_EXIT (pid >= 0);
  if (pid == 0)
    {
      int ret = overdue () != 0 || many_missed () != 0;
      fflush (stdout);
      _exit (ret);
    }

  int st;
  struct timespec start, now;
  clock_gettime (CLOCK_MONOTONIC, &start);
  do
    {
      if (waitpid (pid, &st, WNOHANG) == pid)
	{
	  TEST_VERIFY (WIFEXITED (st) && WEXITSTATUS (st) == 0);
	  return 0;
	}
      usleep (10000);
      clock_gettime (CLOCK_MONOTONIC, &now);
    }
  while (now.tv_sec - start.tv_sec < 9);
  kill (pid, SIGKILL);
  waitpid (pid, &st, 0);
  FAIL ("the timer mutex was held for more than 8 s");
  return 0;
}
#endif

#include <support/test-driver.c>
