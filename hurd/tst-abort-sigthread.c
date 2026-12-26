/* Copyright (C) 2026 Free Software Foundation, Inc.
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
   License along with the GNU C Library;  if not, see
   <https://www.gnu.org/licenses/>.  */

/* A signal preemptor runs on the signal thread with signal locks held.
   Raising a signal in it (abort () as on a failed assertion, or SIGPIPE
   from writing to a broken pipe) must end the process with that signal
   rather than leave it waiting on itself for ever.  */

#include <signal.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include <hurd/sigpreempt.h>

#include <support/check.h>

static int broken_pipe_fd = -1;

static __sighandler_t
preempt_abort (struct hurd_signal_preemptor *preemptor,
	       struct hurd_sigstate *ss, int *signo,
	       struct hurd_signal_detail *detail)
{
  abort ();
}

static __sighandler_t
preempt_broken_pipe (struct hurd_signal_preemptor *preemptor,
		     struct hurd_sigstate *ss, int *signo,
		     struct hurd_signal_detail *detail)
{
  ssize_t unused = write (broken_pipe_fd, "x", 1);
  (void) unused;
  return SIG_ERR;
}

static void
run_once (int sigpipe_case)
{
  struct hurd_signal_preemptor pe;
  sigemptyset (&pe.signals);
  sigaddset (&pe.signals, SIGUSR1);
  pe.first = 0;
  pe.last = ~0UL;
  pe.preemptor = sigpipe_case ? preempt_broken_pipe : preempt_abort;
  pe.handler = SIG_DFL;
  pe.next = NULL;

  pid_t pid = fork ();
  TEST_VERIFY (pid >= 0);
  if (pid == 0)
    {
      if (sigpipe_case)
	{
	  int fds[2];
	  if (pipe (fds) != 0)
	    _exit (100);
	  close (fds[0]);
	  broken_pipe_fd = fds[1];
	}
      hurd_preempt_signals (&pe);
      kill (getpid (), SIGUSR1);
      usleep (2000000);
      _exit (2);
    }

  struct timespec start, now;
  TEST_COMPARE (clock_gettime (CLOCK_MONOTONIC, &start), 0);
  int status = 0;
  pid_t waited = 0;
  struct timespec pause_ts = { .tv_sec = 0, .tv_nsec = 20000000 };
  for (;;)
    {
      waited = waitpid (pid, &status, WNOHANG);
      if (waited == pid)
	break;
      TEST_COMPARE (clock_gettime (CLOCK_MONOTONIC, &now), 0);
      if (now.tv_sec - start.tv_sec >= 5)
	{
	  kill (pid, SIGKILL);
	  TEST_COMPARE (waitpid (pid, &status, 0), pid);
	  FAIL_EXIT1 ("child %d did not exit within 5 s (%s); killed by SIGKILL (wait status %#x)",
		      (int) pid, sigpipe_case ? "SIGPIPE case" : "abort case", status);
	}
      nanosleep (&pause_ts, NULL);
    }

  TEST_VERIFY (WIFSIGNALED (status));
  TEST_COMPARE (WTERMSIG (status), sigpipe_case ? SIGPIPE : SIGABRT);
}

static int
do_test (void)
{
  for (int i = 0; i < 3; i++)
    {
      run_once (0);
      run_once (1);
    }
  return 0;
}

#include <support/test-driver.c>
