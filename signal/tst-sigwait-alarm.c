/* ITIMER_REAL is reloaded or disarmed once for each expiry, whoever takes
   the SIGALRM.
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
#include <stddef.h>
#include <support/check.h>
#include <support/xsignal.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

static volatile sig_atomic_t handled;

static void
handler (int sig)
{
  handled++;
}

static void
disarm (const sigset_t *set)
{
  static const struct itimerval off;
  static const struct timespec zero;

  TEST_COMPARE (setitimer (ITIMER_REAL, &off, NULL), 0);
  sigtimedwait (set, NULL, &zero);
}

static int
do_test (void)
{
  static const struct timespec some = { .tv_sec = 2, .tv_nsec = 500000000 };
  static const struct timespec short_while = { .tv_sec = 1,
					       .tv_nsec = 500000000 };
  static const struct itimerval late_first
    = { .it_value = { .tv_sec = 3 }, .it_interval = { .tv_usec = 200000 } };
  struct sigaction sa = { .sa_handler = handler };
  sigset_t set;
  int sig, i;

  xsigaction (SIGALRM, &sa, NULL);
  sigemptyset (&set);
  sigaddset (&set, SIGALRM);
  TEST_COMPARE (sigprocmask (SIG_BLOCK, &set, NULL), 0);

  /* A one-shot alarm which sigwait takes does not come again.  */
  alarm (1);
  sig = 0;
  TEST_COMPARE (sigwait (&set, &sig), 0);
  TEST_COMPARE (sig, SIGALRM);
  errno = 0;
  TEST_COMPARE (sigtimedwait (&set, NULL, &some), -1);
  TEST_COMPARE (errno, EAGAIN);
  disarm (&set);

  /* A periodic timer whose first signal sigwait takes goes on with the
     interval, not with the time to the first signal.  */
  TEST_COMPARE (setitimer (ITIMER_REAL, &late_first, NULL), 0);
  sig = 0;
  TEST_COMPARE (sigwait (&set, &sig), 0);
  TEST_COMPARE (sig, SIGALRM);
  TEST_COMPARE (sigtimedwait (&set, NULL, &short_while), SIGALRM);
  disarm (&set);

  /* A SIGALRM which stays pending while another alarm is set does not cancel
     that alarm when it is delivered.  */
  handled = 0;
  alarm (1);
  nanosleep (&(struct timespec) { .tv_sec = 2 }, NULL);
  TEST_COMPARE (alarm (3), 0);
  TEST_COMPARE (sigprocmask (SIG_UNBLOCK, &set, NULL), 0);
  TEST_COMPARE (handled, 1);
  for (i = 0; i < 60 && handled < 2; i++)
    nanosleep (&(struct timespec) { .tv_nsec = 100000000 }, NULL);
  TEST_COMPARE (handled, 2);

  return 0;
}

#define TIMEOUT 60
#include <support/test-driver.c>
