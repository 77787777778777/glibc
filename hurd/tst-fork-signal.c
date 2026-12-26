/* A thread can fork while a signal is on its way to it.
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

#include <mach.h>
#include <mach/thread_switch.h>
#include <hurd/signal.h>
#include <hurd/sigpreempt.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <unistd.h>

#include <support/check.h>
#include <support/xsignal.h>
#include <support/xthread.h>
#include <support/xunistd.h>

static volatile sig_atomic_t asked, taken;

/* The signal thread calls this with the state of the receiver locked, and
   takes another lock when it is back.  fork needs both of them.  */
static sighandler_t
slow_preemptor (struct hurd_signal_preemptor *preemptor,
		struct hurd_sigstate *ss, int *signo,
		struct hurd_signal_detail *detail)
{
  asked = 1;
  thread_switch (MACH_PORT_NULL, SWITCH_OPTION_WAIT, 500);
  return SIG_ERR;
}

static void
handler (int signo)
{
  ++taken;
}

static void *
sender (void *arg)
{
  /* The other thread is to take the signal.  */
  sigset_t set;
  sigemptyset (&set);
  sigaddset (&set, SIGUSR1);
  xpthread_sigmask (SIG_BLOCK, &set, NULL);
  TEST_COMPARE (kill (getpid (), SIGUSR1), 0);
  return NULL;
}

static int
do_test (void)
{
  struct hurd_sigstate *ss = _hurd_self_sigstate ();
  struct hurd_signal_preemptor preemptor =
    {
      .last = ~0UL,
      .preemptor = slow_preemptor,
      .next = ss->preemptors
    };
  sigemptyset (&preemptor.signals);
  sigaddset (&preemptor.signals, SIGUSR1);
  ss->preemptors = &preemptor;
  xsignal (SIGUSR1, handler);

  pthread_t thread = xpthread_create (NULL, sender, NULL);
  /* Do not make a call that needs the lock while waiting.  */
  while (! asked)
    sched_yield ();

  pid_t pid = xfork ();
  if (pid == 0)
    _exit (0);
  int status;
  TEST_COMPARE (xwaitpid (pid, &status, 0), pid);
  TEST_COMPARE (status, 0);

  xpthread_join (thread);
  TEST_COMPARE (taken, 1);
  ss->preemptors = preemptor.next;
  return 0;
}

#include <support/test-driver.c>
