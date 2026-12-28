/* Test timers on CLOCK_MONOTONIC.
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
#include <stdbool.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

#include <support/check.h>
#include <support/timespec.h>
#include <support/xsignal.h>
#include <support/xthread.h>
#include <support/xtime.h>
#include <support/xunistd.h>

#define MSEC 1000000L

static long int
elapsed_ms (clockid_t clock, const struct timespec *start)
{
  struct timespec now = xclock_now (clock);
  struct timespec d = timespec_sub (now, *start);
  return d.tv_sec * 1000 + d.tv_nsec / MSEC;
}

/* Sleep for MS milliseconds of CLOCK_MONOTONIC, whatever interrupts.  */
static void
sleep_ms (long int ms)
{
  struct timespec until = xclock_now (CLOCK_MONOTONIC);
  until = timespec_add (until, make_timespec (ms / 1000, ms % 1000 * MSEC));
  while (clock_nanosleep (CLOCK_MONOTONIC, TIMER_ABSTIME, &until, NULL) != 0)
    ;
}

static timer_t
create (int notify, int signo, void (*function) (union sigval))
{
  struct sigevent ev =
    {
      .sigev_notify = notify,
      .sigev_signo = signo,
      .sigev_notify_function = function,
    };
  timer_t timer;
  TEST_COMPARE (timer_create (CLOCK_MONOTONIC, &ev, &timer), 0);
  return timer;
}

static void
arm (timer_t timer, int flags, struct timespec value, long int interval_ms)
{
  struct itimerspec it =
    {
      .it_value = value,
      .it_interval = make_timespec (interval_ms / 1000,
				    interval_ms % 1000 * MSEC),
    };
  TEST_COMPARE (timer_settime (timer, flags, &it, NULL), 0);
}

/* Only the clocks which can drive a timer are accepted.  */
static void
check_refused (void)
{
  struct sigevent ev = { .sigev_notify = SIGEV_NONE };
  timer_t timer;
  const clockid_t cannot[] =
    {
#ifdef CLOCK_MONOTONIC_RAW
      CLOCK_MONOTONIC_RAW,
#endif
#ifdef CLOCK_REALTIME_COARSE
      CLOCK_REALTIME_COARSE,
#endif
#ifdef CLOCK_MONOTONIC_COARSE
      CLOCK_MONOTONIC_COARSE,
#endif
    };

  for (int i = 0; i < sizeof cannot / sizeof cannot[0]; i++)
    {
      errno = 0;
      TEST_COMPARE (timer_create (cannot[i], &ev, &timer), -1);
      TEST_COMPARE (errno, ENOTSUP);
    }

  errno = 0;
  TEST_COMPARE (timer_create (12345, &ev, &timer), -1);
  TEST_COMPARE (errno, EINVAL);
}

/* The remaining time of a timer armed relatively and with an absolute
   CLOCK_MONOTONIC time.  */
static void
check_remaining (void)
{
  timer_t timer = create (SIGEV_NONE, 0, NULL);
  struct itimerspec left;

  for (int absolute = 0; absolute <= 1; absolute++)
    {
      struct timespec value = make_timespec (10, 0);
      if (absolute)
	value = timespec_add (xclock_now (CLOCK_MONOTONIC), value);
      arm (timer, absolute ? TIMER_ABSTIME : 0, value, 7000);
      TEST_COMPARE (timer_gettime (timer, &left), 0);
      TEST_VERIFY (left.it_value.tv_sec >= 8 && left.it_value.tv_sec <= 10);
      TEST_COMPARE (left.it_interval.tv_sec, 7);
    }

  arm (timer, 0, make_timespec (0, 100 * MSEC), 0);
  sleep_ms (300);
  TEST_COMPARE (timer_gettime (timer, &left), 0);
  TEST_COMPARE (left.it_value.tv_sec, 0);
  TEST_COMPARE (left.it_value.tv_nsec, 0);

  TEST_COMPARE (timer_delete (timer), 0);
}

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static int expired;
static int overruns;
static timer_t slow_timer;

static void
count (union sigval unused)
{
  xpthread_mutex_lock (&lock);
  ++expired;
  xpthread_mutex_unlock (&lock);
}

/* Takes longer than the interval, so that expiries are missed.  */
static void
count_slowly (union sigval unused)
{
  int over = timer_getoverrun (slow_timer);
  xpthread_mutex_lock (&lock);
  ++expired;
  overruns += over > 0 ? over : 0;
  xpthread_mutex_unlock (&lock);
  sleep_ms (100);
}

static int
expiries (void)
{
  xpthread_mutex_lock (&lock);
  int n = expired;
  xpthread_mutex_unlock (&lock);
  return n;
}

/* Expiry, repetition and overruns in a notification thread, armed
   relatively and with an absolute time.  */
static void
check_thread_notification (void)
{
  for (int absolute = 0; absolute <= 1; absolute++)
    {
      timer_t timer = create (SIGEV_THREAD, 0, count);
      xpthread_mutex_lock (&lock);
      expired = 0;
      xpthread_mutex_unlock (&lock);

      struct timespec start = xclock_now (CLOCK_MONOTONIC);
      struct timespec value = make_timespec (0, 20 * MSEC);
      if (absolute)
	value = timespec_add (start, value);
      arm (timer, absolute ? TIMER_ABSTIME : 0, value, 20);

      while (expiries () < 10 && elapsed_ms (CLOCK_MONOTONIC, &start) < 10000)
	sleep_ms (10);
      TEST_VERIFY (expiries () >= 10);
      /* The tenth expiry cannot come before 200 ms.  */
      TEST_VERIFY (elapsed_ms (CLOCK_MONOTONIC, &start) >= 200);
      TEST_COMPARE (timer_delete (timer), 0);
    }

  /* An absolute time in the past expires at once.  */
  timer_t timer = create (SIGEV_THREAD, 0, count);
  xpthread_mutex_lock (&lock);
  expired = 0;
  xpthread_mutex_unlock (&lock);
  struct timespec start = xclock_now (CLOCK_MONOTONIC);
  arm (timer, TIMER_ABSTIME, make_timespec (0, 1), 0);
  while (expiries () == 0 && elapsed_ms (CLOCK_MONOTONIC, &start) < 10000)
    sleep_ms (10);
  TEST_COMPARE (expiries (), 1);
  TEST_COMPARE (timer_delete (timer), 0);

  /* Calls and overruns together account for the time.  */
  slow_timer = create (SIGEV_THREAD, 0, count_slowly);
  xpthread_mutex_lock (&lock);
  expired = overruns = 0;
  xpthread_mutex_unlock (&lock);
  start = xclock_now (CLOCK_MONOTONIC);
  arm (slow_timer, 0, make_timespec (0, 10 * MSEC), 10);
  sleep_ms (1000);
  arm (slow_timer, 0, make_timespec (0, 0), 0);
  xpthread_mutex_lock (&lock);
  int calls = expired, missed = overruns;
  xpthread_mutex_unlock (&lock);
  if (calls + missed < 50)
    FAIL ("%d calls and %d overruns in a second of a 10 ms timer",
	  calls, missed);
  TEST_COMPARE (timer_delete (slow_timer), 0);
}

static volatile sig_atomic_t signals;

static void
on_signal (int signo)
{
  ++signals;
}

/* What a language run time does for its tick: a periodic SIGVTALRM.  */
static void
check_signal_notification (void)
{
  struct sigaction sa = { .sa_handler = on_signal, .sa_flags = SA_RESTART };
  xsigaction (SIGVTALRM, &sa, NULL);

  timer_t timer = create (SIGEV_SIGNAL, SIGVTALRM, NULL);
  signals = 0;
  struct timespec start = xclock_now (CLOCK_MONOTONIC);
  arm (timer, 0, make_timespec (0, 10 * MSEC), 10);
  while (signals < 20 && elapsed_ms (CLOCK_MONOTONIC, &start) < 10000)
    sleep_ms (10);
  TEST_VERIFY (signals >= 20);
  TEST_VERIFY (elapsed_ms (CLOCK_MONOTONIC, &start) >= 200);
  TEST_COMPARE (timer_delete (timer), 0);

  signal (SIGVTALRM, SIG_IGN);
}

/* Waiting for a timer which is far away takes no processor time.  */
static void
check_idle (void)
{
  timer_t timer = create (SIGEV_NONE, 0, NULL);
  arm (timer, 0, make_timespec (100, 0), 0);
  sleep_ms (100);
  struct timespec before = xclock_now (CLOCK_PROCESS_CPUTIME_ID);
  sleep_ms (1000);
  long int used = elapsed_ms (CLOCK_PROCESS_CPUTIME_ID, &before);
  if (used >= 500)
    FAIL ("%ld ms of processor time in one second of waiting", used);
  TEST_COMPARE (timer_delete (timer), 0);
}

/* The child of a fork has no timer threads of the parent's.  */
static void
check_fork (void)
{
  pid_t pid = xfork ();
  if (pid == 0)
    {
      check_signal_notification ();
      _exit (0);
    }
  int status;
  xwaitpid (pid, &status, 0);
  TEST_COMPARE (status, 0);
}

static int
do_test (void)
{
  if (sysconf (_SC_MONOTONIC_CLOCK) <= 0)
    FAIL_UNSUPPORTED ("no CLOCK_MONOTONIC");

  check_refused ();
  check_remaining ();
  check_thread_notification ();
  check_signal_notification ();
  check_idle ();
  check_fork ();
  return 0;
}

#include <support/test-driver.c>
