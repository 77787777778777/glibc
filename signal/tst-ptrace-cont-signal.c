/* Test that a signal given to a traced process by PTRACE_CONT is delivered.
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

/* A traced process stops before it takes a signal.  When the tracer
   continues it and names that signal, the handler has to run, and the
   tracer must not be told about the same signal a second time.  */

#include <signal.h>
#include <sys/ptrace.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include <support/check.h>
#include <support/test-driver.h>
#include <support/xsignal.h>
#include <support/xunistd.h>

static volatile sig_atomic_t handled;

static void
handler (int sig)
{
  handled = 1;
}

static _Noreturn void
child (void)
{
  xsignal (SIGUSR1, handler);

  if (ptrace (PTRACE_TRACEME, 0, NULL, NULL) != 0)
    _exit (EXIT_UNSUPPORTED);

  TEST_COMPARE (raise (SIGUSR1), 0);

  /* The handler may run a moment after the tracer has continued us.  */
  for (int i = 0; i < 1000 && !handled; ++i)
    nanosleep (&(struct timespec) { .tv_nsec = 10 * 1000 * 1000 }, NULL);

  _exit (handled ? 0 : 1);
}

static int
do_test (void)
{
  pid_t pid = xfork ();
  if (pid == 0)
    child ();

  int status;
  xwaitpid (pid, &status, WUNTRACED);
  if (WIFEXITED (status) && WEXITSTATUS (status) == EXIT_UNSUPPORTED)
    FAIL_UNSUPPORTED ("the process cannot be traced");
  TEST_VERIFY_EXIT (WIFSTOPPED (status));
  TEST_COMPARE (WSTOPSIG (status), SIGUSR1);

  /* An address of 1 means: continue where the process stopped.  */
  TEST_COMPARE (ptrace (PTRACE_CONT, pid, (void *) 1, (long) SIGUSR1), 0);

  xwaitpid (pid, &status, WUNTRACED);
  if (WIFSTOPPED (status))
    {
      FAIL ("stopped again by signal %d instead of taking it",
	    WSTOPSIG (status));
      TEST_COMPARE (kill (pid, SIGKILL), 0);
      xwaitpid (pid, &status, 0);
    }
  else
    {
      TEST_VERIFY (WIFEXITED (status));
      TEST_COMPARE (WEXITSTATUS (status), 0);
    }

  return 0;
}

#include <support/test-driver.c>
