/* select, pselect, poll and ppoll without descriptors wait the whole time,
   and a signal ends the wait.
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
#include <limits.h>
#include <poll.h>
#include <signal.h>
#include <sys/select.h>
#include <time.h>
#include <unistd.h>
#include <support/check.h>
#include <support/timespec.h>
#include <support/xsignal.h>
#include <support/xtime.h>

static void
on_alarm (int sig)
{
}

/* A time of 25 ms is over only after 25 ms.  */
static void
short_waits (void)
{
  for (int i = 0; i < 20; i++)
    {
      struct timespec length = make_timespec (0, 25000000), until;
      struct timeval tv = { 0, 25000 };

      xclock_gettime (CLOCK_MONOTONIC, &until);
      until = timespec_add (until, length);
      TEST_COMPARE (pselect (0, NULL, NULL, NULL, &length, NULL), 0);
      TEST_TIMESPEC_NOW_OR_AFTER (CLOCK_MONOTONIC, until);

      xclock_gettime (CLOCK_MONOTONIC, &until);
      until = timespec_add (until, length);
      TEST_COMPARE (select (0, NULL, NULL, NULL, &tv), 0);
      TEST_TIMESPEC_NOW_OR_AFTER (CLOCK_MONOTONIC, until);

      xclock_gettime (CLOCK_MONOTONIC, &until);
      until = timespec_add (until, length);
      TEST_COMPARE (poll (NULL, 0, 25), 0);
      TEST_TIMESPEC_NOW_OR_AFTER (CLOCK_MONOTONIC, until);
    }
}

#define ENDED_BY_ALARM(call)			\
  do						\
    {						\
      alarm (2);				\
      TEST_COMPARE (call, -1);			\
      TEST_COMPARE (errno, EINTR);		\
      alarm (0);				\
    }						\
  while (0)

static int
do_test (void)
{
  struct sigaction sa = { .sa_handler = on_alarm };
  xsigaction (SIGALRM, &sa, NULL);

  short_waits ();

  /* Past 32 bits of ticks, past 32 bits of milliseconds.  */
  struct timespec ts = make_timespec (42950, 0);
  ENDED_BY_ALARM (pselect (0, NULL, NULL, NULL, &ts, NULL));
  struct timeval tv = { 42950, 0 };
  ENDED_BY_ALARM (select (0, NULL, NULL, NULL, &tv));
  ENDED_BY_ALARM (poll (NULL, 0, INT_MAX));
  ts = make_timespec (4294968, 0);
  ENDED_BY_ALARM (ppoll (NULL, 0, &ts, NULL));

  /* With a signal mask: the signal is let in during the call only.  */
  sigset_t blocked, during, after;
  sigemptyset (&blocked);
  sigaddset (&blocked, SIGALRM);
  TEST_COMPARE (sigprocmask (SIG_BLOCK, &blocked, &during), 0);
  sigdelset (&during, SIGALRM);
  ts = make_timespec (42950, 0);
  ENDED_BY_ALARM (pselect (0, NULL, NULL, NULL, &ts, &during));
  TEST_COMPARE (sigprocmask (SIG_BLOCK, NULL, &after), 0);
  TEST_VERIFY (sigismember (&after, SIGALRM));

  ts = make_timespec (0, 25000000);
  TEST_COMPARE (pselect (0, NULL, NULL, NULL, &ts, &during), 0);
  TEST_COMPARE (sigprocmask (SIG_BLOCK, NULL, &after), 0);
  TEST_VERIFY (sigismember (&after, SIGALRM));

  return 0;
}

#include <support/test-driver.c>
