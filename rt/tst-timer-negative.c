/* timer_settime refuses negative seconds in the value and the interval.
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
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include <support/check.h>

static int
try (const struct itimerspec *it, int flags)
{
  struct sigevent ev;
  timer_t t;

  memset (&ev, 0, sizeof ev);
  ev.sigev_notify = SIGEV_NONE;
  if (timer_create (CLOCK_MONOTONIC, &ev, &t) != 0)
    return 1;
  errno = 0;
  if (timer_settime (t, flags, it, NULL) != -1 || errno != EINVAL)
    return 1;
  return 0;
}

static int
negative_relative (void)
{
  struct itimerspec it;
  memset (&it, 0, sizeof it);
  it.it_value.tv_sec = -1;
  return try (&it, 0);
}

static int
negative_absolute (void)
{
  struct itimerspec it;
  memset (&it, 0, sizeof it);
  it.it_value.tv_sec = -1;
  return try (&it, TIMER_ABSTIME);
}

static int
negative_interval (void)
{
  struct itimerspec it;
  memset (&it, 0, sizeof it);
  it.it_value.tv_nsec = 100000000;
  it.it_interval.tv_sec = -1;
  return try (&it, 0);
}

static void
run (const char *what, int (*fn) (void))
{
  pid_t pid = fork ();
  TEST_VERIFY_EXIT (pid >= 0);
  if (pid == 0)
    _exit (fn ());
  int st, waited = 0;
  while (waited < 4000)
    {
      if (waitpid (pid, &st, WNOHANG) == pid)
	{
	  if (!(WIFEXITED (st) && WEXITSTATUS (st) == 0))
	    FAIL ("%s: negative time not refused", what);
	  return;
	}
      usleep (1000);
      waited++;
    }
  kill (pid, SIGKILL);
  waitpid (pid, &st, 0);
  FAIL ("%s: the timer thread kept the mutex", what);
}

static int
do_test (void)
{
  run ("relative value", negative_relative);
  run ("absolute value", negative_absolute);
  run ("interval", negative_interval);
  return 0;
}

#include <support/test-driver.c>
