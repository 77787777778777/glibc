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
#include <unistd.h>
#include <sys/wait.h>
#include <hurd.h>
#include <hurd/signal.h>

#include <pt-internal.h>
#include <shlib-compat.h>
#include <ldsodefs.h>

int
__pthread_kill (pthread_t thread, int sig)
{
  struct __pthread *pthread;
  struct hurd_signal_detail detail;
  struct hurd_sigstate *ss;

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

  if (pthread->kernel_thread == MACH_PORT_DEAD)
    /* The pthread ID is still valid but we cannot send a signal any more.  */
    return 0;

  ss = _hurd_thread_sigstate (pthread->kernel_thread);
  assert (ss);

  if (sig == 0)
    return 0;

  detail.exc = 0;
  detail.code = sig;
  detail.error = 0;

  __spin_lock (&ss->lock);
  return _hurd_raise_signal (ss, sig, &detail);
}

versioned_symbol (libc, __pthread_kill, pthread_kill, GLIBC_2_43);

#if OTHER_SHLIB_COMPAT (libpthread, GLIBC_2_12, GLIBC_2_43)
compat_symbol (libpthread, __pthread_kill, pthread_kill, GLIBC_2_12);
#endif
