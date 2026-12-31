/* Test the code of a signal which a program sends to itself.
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

/* A positive si_code says which fault has caused the signal.  raise used to
   give the number of the signal, so that SIGFPE seemed to come from a
   subscript out of range, and SIGILL from an illegal trap.  */

#include <array_length.h>
#include <pthread.h>
#include <signal.h>

#include <support/check.h>
#include <support/xsignal.h>

static volatile sig_atomic_t code;

static void
handler (int sig, siginfo_t *info, void *ctx)
{
  code = info->si_code;
}

static int
do_test (void)
{
  static const int signals[] = { SIGUSR1, SIGFPE, SIGILL };
  struct sigaction act = { .sa_sigaction = handler, .sa_flags = SA_SIGINFO };

  sigemptyset (&act.sa_mask);
  for (int i = 0; i < array_length (signals); i++)
    {
      xsigaction (signals[i], &act, NULL);

      code = -1;
      TEST_COMPARE (raise (signals[i]), 0);
      TEST_COMPARE (code, SI_USER);

      code = -1;
      TEST_COMPARE (pthread_kill (pthread_self (), signals[i]), 0);
      TEST_COMPARE (code, SI_USER);
    }
  return 0;
}

#include <support/test-driver.c>
