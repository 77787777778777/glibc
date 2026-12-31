/* A handler's mask cannot block SIGKILL or SIGSTOP.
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

/* POSIX says that signals which cannot be caught (SIGKILL, SIGSTOP) are
   silently excluded from any signal mask.  A handler which names them in
   sa_mask runs without them blocked, while the other signals of sa_mask
   and the signal being handled are blocked, and the mask is restored when
   the handler returns.  */

#include <signal.h>
#include <stddef.h>
#include <string.h>

#include <support/check.h>

static volatile sig_atomic_t calls;
static volatile sig_atomic_t blocked_kill;
static volatile sig_atomic_t blocked_stop;
static volatile sig_atomic_t blocked_usr2;
static volatile sig_atomic_t blocked_self;

static void
handler (int signo)
{
  sigset_t now;

  ++calls;
  if (sigprocmask (SIG_BLOCK, NULL, &now) != 0)
    {
      blocked_self = -1;
      return;
    }

  blocked_kill = sigismember (&now, SIGKILL);
  blocked_stop = sigismember (&now, SIGSTOP);
  blocked_usr2 = sigismember (&now, SIGUSR2);
  blocked_self = sigismember (&now, signo);
}

/* Run SIGUSR1, a handler of which has UNMASKABLE in sa_mask beside
   SIGUSR2.  */
static void
check_one (int unmaskable)
{
  struct sigaction act;
  sigset_t now;

  memset (&act, 0, sizeof act);
  act.sa_handler = handler;
  sigemptyset (&act.sa_mask);
  TEST_COMPARE (sigaddset (&act.sa_mask, SIGUSR2), 0);
  TEST_COMPARE (sigaddset (&act.sa_mask, unmaskable), 0);

  calls = 0;
  blocked_kill = blocked_stop = blocked_usr2 = blocked_self = -1;

  TEST_COMPARE (sigaction (SIGUSR1, &act, NULL), 0);
  TEST_COMPARE (raise (SIGUSR1), 0);
  TEST_COMPARE (calls, 1);

  /* The signal being handled and the rest of sa_mask are blocked.  */
  TEST_COMPARE (blocked_self, 1);
  TEST_COMPARE (blocked_usr2, 1);

  /* SIGKILL and SIGSTOP are not.  */
  TEST_COMPARE (blocked_kill, 0);
  TEST_COMPARE (blocked_stop, 0);

  /* The mask is what it was before the handler.  */
  TEST_COMPARE (sigprocmask (SIG_BLOCK, NULL, &now), 0);
  TEST_COMPARE (sigismember (&now, SIGUSR1), 0);
  TEST_COMPARE (sigismember (&now, SIGUSR2), 0);
}

static int
do_test (void)
{
  check_one (SIGKILL);
  check_one (SIGSTOP);
  return 0;
}

#include <support/test-driver.c>
