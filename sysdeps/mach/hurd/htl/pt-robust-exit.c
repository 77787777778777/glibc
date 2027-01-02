/* Handle robust mutexes held by an exiting thread.  Hurd on Mach version.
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
   License along with the GNU C Library;  if not, see
   <https://www.gnu.org/licenses/>.  */

#include <pthread.h>
#include <atomic.h>
#include <hurdlock.h>

#include <pt-internal.h>

/* There is no kernel robust list on Hurd; held robust mutexes are
   tracked per thread (see pt-mutex.h).  Mark any still held by the
   exiting thread dead-owner and wake a waiter, which then acquires
   with EOWNERDEAD.  Called from __pthread_exit before sigstate
   destruction.  */
void
__pthread_robust_exit (struct __pthread *self)
{
  pthread_mutex_t *mtxp;

  while ((mtxp = self->robust_head) != NULL)
    {
      int flags = mtxp->__flags & GSYNC_SHARED;

      self->robust_head = mtxp->__pointer_aligned;
      mtxp->__pointer_aligned = NULL;
      /* A later thread with the same number is not the owner.  */
      mtxp->__owner_id = 0;
      atomic_fetch_or_release (&mtxp->__lock, LLL_DEAD_OWNER);
      /* From here on another thread can have the mutex, since waiters look
	 at the word by themselves from time to time: do not write to it.  */
      __lll_wake (&mtxp->__lock, flags);
    }
}
libc_hidden_def (__pthread_robust_exit)
