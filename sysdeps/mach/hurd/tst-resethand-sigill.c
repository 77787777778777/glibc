/* SA_RESETHAND resets the handler for SIGILL and SIGTRAP too.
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

#include <signal.h>

#include <support/check.h>
#include <support/xsignal.h>

static volatile sig_atomic_t calls;

static void
handler (int sig)
{
  ++calls;
}

static void
check (int sig)
{
  struct sigaction sa = { .sa_handler = handler, .sa_flags = SA_RESETHAND };
  struct sigaction old;
  calls = 0;
  xsigaction (sig, &sa, NULL);
  xraise (sig);
  TEST_COMPARE (calls, 1);
  xsigaction (sig, NULL, &old);
  TEST_VERIFY (old.sa_handler == SIG_DFL);
}

static int
do_test (void)
{
  check (SIGUSR1);
  check (SIGILL);
  check (SIGTRAP);
  return 0;
}

#include <support/test-driver.c>
