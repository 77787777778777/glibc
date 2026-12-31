/* What sigaltstack stores and refuses.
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

/* sigaltstack has to fail with EINVAL for flags other than SS_DISABLE, with
   ENOMEM for a size below MINSIGSTKSZ, and with EPERM when a handler wants
   to change the stack on which it runs.  With SS_DISABLE it has to ignore
   ss_sp and ss_size.  Like Linux, it takes SS_ONSTACK as if no flag had been
   given, as old programs pass it.  */

#include <errno.h>
#include <signal.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <support/check.h>

static void *stack_mem;
static volatile sig_atomic_t handler_errno;
static volatile sig_atomic_t handler_query_flags;

static void
handler (int signo)
{
  stack_t cur, other;
  sigset_t now;

  memset (&cur, 0, sizeof cur);
  /* The stack in use is reported as SS_ONSTACK.  */
  if (sigaltstack (NULL, &cur) != 0)
    handler_errno = -1;
  else
    handler_query_flags = cur.ss_flags;

  /* It cannot be changed ... */
  memset (&other, 0, sizeof other);
  other.ss_sp = stack_mem;
  other.ss_size = SIGSTKSZ;
  other.ss_flags = 0;
  errno = 0;
  if (sigaltstack (&other, NULL) == 0)
    handler_errno = 1;		/* A change on the stack in use was let through.  */
  else if (errno != EPERM)
    handler_errno = errno ? errno : -3;

  /* ... nor disabled.  */
  other.ss_flags = SS_DISABLE;
  errno = 0;
  if (sigaltstack (&other, NULL) == 0)
    handler_errno = 2;		/* A disable on the stack in use was let through.  */
  else if (errno != EPERM && handler_errno == 0)
    handler_errno = errno ? errno : -3;

  /* A query of the mask still works.  */
  if (sigprocmask (SIG_BLOCK, NULL, &now) != 0)
    handler_errno = -2;
}

static int
do_test (void)
{
  stack_t ss, old, got;
  struct sigaction act;
  size_t pagesize = sysconf (_SC_PAGESIZE);

  TEST_VERIFY_EXIT (pagesize > 0);
  stack_mem = malloc (SIGSTKSZ);
  TEST_VERIFY_EXIT (stack_mem != NULL);

  /* A new thread has no alternate stack.  */
  memset (&old, 0, sizeof old);
  TEST_COMPARE (sigaltstack (NULL, &old), 0);
  TEST_COMPARE (old.ss_flags, SS_DISABLE);

  /* SS_ONSTACK in the argument is taken and cleared, as Linux does: it
     cannot name the stack being made.  */
  memset (&ss, 0, sizeof ss);
  ss.ss_sp = stack_mem;
  ss.ss_size = SIGSTKSZ;
  ss.ss_flags = SS_ONSTACK;
  TEST_COMPARE (sigaltstack (&ss, NULL), 0);
  TEST_COMPARE (sigaltstack (NULL, &got), 0);
  TEST_COMPARE (got.ss_flags, 0);
  TEST_VERIFY (got.ss_sp == stack_mem);
  TEST_VERIFY (got.ss_size == SIGSTKSZ);

  /* SS_DISABLE beside another flag, and a flag nobody knows, are
     EINVAL.  */
  ss.ss_flags = SS_DISABLE | SS_ONSTACK;
  errno = 0;
  TEST_COMPARE (sigaltstack (&ss, NULL), -1);
  TEST_COMPARE (errno, EINVAL);
  ss.ss_flags = 0x100;
  errno = 0;
  TEST_COMPARE (sigaltstack (&ss, NULL), -1);
  TEST_COMPARE (errno, EINVAL);

  /* A stack shorter than MINSIGSTKSZ is refused.  */
  ss.ss_flags = 0;
  ss.ss_size = MINSIGSTKSZ - 1;
  errno = 0;
  TEST_COMPARE (sigaltstack (&ss, NULL), -1);
  TEST_COMPARE (errno, ENOMEM);

  /* The smallest stack is taken.  */
  ss.ss_size = MINSIGSTKSZ;
  TEST_COMPARE (sigaltstack (&ss, NULL), 0);
  TEST_COMPARE (sigaltstack (NULL, &got), 0);
  TEST_COMPARE (got.ss_flags, 0);
  TEST_VERIFY (got.ss_sp == stack_mem);
  TEST_VERIFY (got.ss_size == MINSIGSTKSZ);

  /* A handler on the stack cannot change or disable it, and sees
     SS_ONSTACK.  */
  memset (&act, 0, sizeof act);
  act.sa_handler = handler;
  act.sa_flags = SA_ONSTACK;
  sigemptyset (&act.sa_mask);
  TEST_COMPARE (sigaction (SIGUSR1, &act, NULL), 0);
  handler_errno = 0;
  handler_query_flags = 0;
  TEST_COMPARE (raise (SIGUSR1), 0);
  TEST_COMPARE (handler_errno, 0);
  TEST_COMPARE (handler_query_flags, SS_ONSTACK);

  /* SS_DISABLE silences the stack and ignores the pointer and size.  */
  memset (&ss, 0, sizeof ss);
  ss.ss_sp = (void *) (uintptr_t) 0x1000;
  ss.ss_size = 1;
  ss.ss_flags = SS_DISABLE;
  TEST_COMPARE (sigaltstack (&ss, NULL), 0);
  TEST_COMPARE (sigaltstack (NULL, &got), 0);
  TEST_COMPARE (got.ss_flags, SS_DISABLE);
  TEST_VERIFY (got.ss_sp == NULL);
  TEST_VERIFY (got.ss_size == 0);

  free (stack_mem);
  return 0;
}

#include <support/test-driver.c>
