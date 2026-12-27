/* Destroy the signal state.  Hurd on Mach version.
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
#include <hurd/signal.h>
#include <lowlevellock.h>

#include <pt-internal.h>

void
__pthread_sigstate_destroy (struct __pthread *thread)
{
  void *crit;

  /* From here on __pthread_kill leaves THREAD alone.  One which has found its
     signal state is done with it when we get the lock.  */
  crit = _hurd_critical_section_lock ();
  lll_lock (thread->exit_lock, LLL_PRIVATE);
  thread->exiting = true;
  lll_unlock (thread->exit_lock, LLL_PRIVATE);
  _hurd_critical_section_unlock (crit);

  if (thread == _pthread_self ())
    {
      struct hurd_sigstate *ss = _hurd_self_sigstate ();

      /* Get no more signals, not even SIGSTOP.  The signal thread takes
	 SS->lock when it finds SS among the others, and holds it until it has
	 delivered the signal to us, so when we have the lock it is not about to
	 interrupt or resume us.  With all signals blocked it leaves us alone
	 afterwards.  If we hold the lock already, _hurd_sigstate_delete sorts
	 it out.  */
      if (ss->debug_owner != thread->kernel_thread)
	{
	  __spin_lock (&ss->lock);
	  __sigfillset (&ss->blocked);
	  __spin_unlock (&ss->lock);
	}
    }

  _hurd_sigstate_delete (thread->kernel_thread);
}
libc_hidden_def (__pthread_sigstate_destroy)
