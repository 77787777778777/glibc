/* pthread_kill.  Hurd version.
   Copyright (C) 2002-2026 Free Software Foundation, Inc.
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

#include <pthread.h>
#include <assert.h>
#include <signal.h>
#include <stdbool.h>
#include <unistd.h>
#include <sys/wait.h>
#include <hurd.h>
#include <hurd/msg.h>
#include <hurd/signal.h>
#include <lowlevellock.h>

#include <pt-internal.h>
#include <shlib-compat.h>
#include <ldsodefs.h>

int
__pthread_kill (pthread_t thread, int sig)
{
  struct __pthread *pthread;
  struct hurd_signal_detail detail;
  struct hurd_sigstate *ss;
  void *crit;
  bool exiting;

  if (sig != 0)
    {
      /* The signal thread cannot deliver a signal to itself: the RPC to
         _hurd_msgport waits for a receiver which is itself, and taking
         _hurd_siglock or ss->lock here would deadlock when the signal
         thread already holds them (e.g. in post_signal's preemptors).
         A signal raised in the signal thread (abort, assertion failure)
         therefore ends the process directly.  */
      thread_t self = __mach_thread_self ();
      int on_sigthread = (self == _hurd_msgport_thread);
      __mach_port_deallocate (__mach_task_self (), self);
      if (on_sigthread)
	_hurd_exit (__W_EXITCODE (0, sig));
    }

  /* Lookup the thread structure for THREAD.  */
  pthread = __pthread_getid (thread);
  if (pthread == NULL)
    return ESRCH;

  if (sig == 0)
    return 0;
  if (sig < 0 || sig >= NSIG)
    return EINVAL;

  detail.exc = 0;
  /* A positive code says which fault has caused the signal.  */
  detail.code = SI_USER;
  detail.error = 0;

  if (pthread == _pthread_self ())
    {
      ss = _hurd_self_sigstate ();
      __spin_lock (&ss->lock);
      return _hurd_raise_signal (ss, sig, &detail);
    }

  /* The signal state of a thread goes away when the thread exits, so hold
     EXIT_LOCK until the signal is pending there.  A signal handler of ours
     could want the same lock, so let it wait.  */
  crit = _hurd_critical_section_lock ();
  lll_lock (pthread->exit_lock, LLL_PRIVATE);
  exiting = pthread->exiting;
  if (!exiting)
    {
      ss = _hurd_thread_sigstate (pthread->kernel_thread);
      assert (ss);
      __spin_lock (&ss->lock);
      __sigaddset (&ss->pending, sig);
      ss->pending_data[sig] = detail;
      __spin_unlock (&ss->lock);
    }
  lll_unlock (pthread->exit_lock, LLL_PRIVATE);
  _hurd_critical_section_unlock (crit);

  if (exiting)
    /* The pthread ID is still valid but we cannot send a signal any more.  */
    return 0;

  /* Have the signal thread look for pending signals, as _hurd_raise_signal
     does.  */
  return __msg_sig_post (_hurd_msgport, 0, 0, __mach_task_self ());
}

versioned_symbol (libc, __pthread_kill, pthread_kill, GLIBC_2_43);

#if OTHER_SHLIB_COMPAT (libpthread, GLIBC_2_12, GLIBC_2_43)
compat_symbol (libpthread, __pthread_kill, pthread_kill, GLIBC_2_12);
#endif
