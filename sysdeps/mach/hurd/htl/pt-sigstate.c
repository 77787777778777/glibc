/* Set a thread's signal state.  Hurd on Mach version.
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
#include <hurd/signal.h>
#include <hurd/msg.h>

#include <pt-internal.h>

error_t
__pthread_sigstate (struct __pthread *thread, int how,
		    const sigset_t *set, sigset_t *oset, int clear_pending)
{
  struct hurd_sigstate *ss;
  void *crit;

  /* _hurd_thread_sigstate takes _hurd_siglock.  A signal handler must not run
     meanwhile: when it returns it may need the signal thread, which takes this
     lock too.  Entering the critical section also makes a new thread look for
     its own signal state now, before its signals are unblocked.  Otherwise it
     would do so later, and a handler which interrupts that would do it again,
     and wait for the lock of the thread that it runs in.  */
  crit = _hurd_critical_section_lock ();
  ss = _hurd_thread_sigstate (thread->kernel_thread);
  _hurd_critical_section_unlock (crit);

  return __sigthreadmask (ss, how, set, oset, clear_pending);
}
libc_hidden_def (__pthread_sigstate)
