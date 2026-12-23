/* pthread_hurd_cond_timedwait_np.  Hurd-specific wait on a condition.
   Copyright (C) 2012-2026 Free Software Foundation, Inc.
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
#include <hurd/signal.h>
#include <time.h>

#include <pt-internal.h>
#include <shlib-compat.h>

extern int __pthread_hurd_cond_timedwait_internal (pthread_cond_t *cond,
						   pthread_mutex_t *mutex,
						   const struct timespec
						   *abstime);

int
__pthread_hurd_cond_timedwait_np (pthread_cond_t *cond,
				  pthread_mutex_t *mutex,
				  const struct timespec *abstime)
{
  return __pthread_hurd_cond_timedwait_internal (cond, mutex, abstime);
}

versioned_symbol (libc, __pthread_hurd_cond_timedwait_np, pthread_hurd_cond_timedwait_np, GLIBC_2_43);

#if OTHER_SHLIB_COMPAT (libpthread, GLIBC_2_21, GLIBC_2_43)
compat_symbol (libpthread, __pthread_hurd_cond_timedwait_np, pthread_hurd_cond_timedwait_np, GLIBC_2_21);
#endif

int
__pthread_hurd_cond_timedwait_internal (pthread_cond_t *cond,
					pthread_mutex_t *mutex,
					const struct timespec *abstime)
{
  struct hurd_sigstate *ss = _hurd_self_sigstate ();
  struct __pthread *self = _pthread_self ();
  error_t err = 0;
  int cancel, drain, lock_err = 0;
  clockid_t clock_id = __pthread_default_condattr.__clock;

  /* This function will be called by hurd_thread_cancel while we are blocked
     We wake up our thread if it's still blocking or about to block, so it will
     progress and notice the cancellation flag.  */
  void cancel_me (void)
  {
    int unblock;

    /* Wakeup only: cancellation itself is observed via the
       ss->cancel flag (hurd_thread_cancel) or cancel_pending
       (pthread_cancel, checked under ss->lock on return).
       Shared body with the HTL hook installed below. */
    __pthread_spin_wait (&cond->__lock);
    unblock = self->prevp != NULL;
    if (unblock)
      __pthread_dequeue (self);
    __pthread_spin_unlock (&cond->__lock);

    if (unblock)
      __pthread_wakeup (self);
  }
  /* HTL cancel hook (pthread_cancel, deferred): same dequeue+wake
     as cancel_me.  self->cancel_hook is invoked by
     __pthread_cancel with cancel_lock held; it must not take
     cancel_lock itself (cancel_me takes only cond->__lock). */
  void htl_cancel_hook (void *arg)
  {
    (void) arg;
    cancel_me ();
  }

  assert (ss->intr_port == MACH_PORT_NULL);	/* Sanity check for signal bugs. */

  if (abstime != NULL && ! valid_nanoseconds (abstime->tv_nsec))
    return EINVAL;

  err = __pthread_mutex_checklocked (mutex);
  if (err)
    return err;

  /* Atomically enqueue our thread on the condition variable's queue of
     waiters, and mark our sigstate to indicate that `cancel_me' must be
     called to wake us up.  We must hold the sigstate lock while acquiring
     the condition variable's lock and tweaking it, so that
     hurd_thread_cancel can never suspend us and then deadlock waiting for
     the condition variable's lock.  */

  /* Register the HTL hook before blocking, as the generic cond
     wait does: without it a deferred pthread_cancel sets pending
     but nothing wakes this thread, which checks only ss->cancel.
     Install under cancel_lock with the pending test, so a racing
     cancel either sees the hook or sets pending before we block.
     Lock order ss->lock -> cancel_lock everywhere here. */
  __spin_lock (&ss->lock);
  __pthread_mutex_lock (&self->cancel_lock);
  if (self->cancel_state == PTHREAD_CANCEL_ENABLE && self->cancel_pending)
    {
      /* Cancelled on entry: return with MUTEX locked (the
	 caller's contract, as on the ss->cancel entry path below). */
      __pthread_mutex_unlock (&self->cancel_lock);
      __spin_unlock (&ss->lock);
      return EINTR;
    }
  self->cancel_hook = htl_cancel_hook;
  self->cancel_hook_arg = NULL;
  /* Enqueue while holding cancel_lock: the hook dequeues+wakes
     only queued waiters, so install+enqueue must be atomic
     against a cancel in the gap, or no wakeup is sent. */
  __pthread_spin_wait (&cond->__lock);
  cancel = ss->cancel;
  if (cancel)
    /* We were cancelled before doing anything.  Don't block at all.  */
    ss->cancel = 0;
  else
    {
      /* Put us on the queue so that pthread_cond_broadcast will know to wake
         us up.  */
      __pthread_enqueue (&cond->__queue, self);
      if (cond->__attr)
	clock_id = cond->__attr->__clock;
      /* Tell hurd_thread_cancel how to unblock us.  */
      ss->cancel_hook = &cancel_me;
    }
  __pthread_spin_unlock (&cond->__lock);
  __pthread_mutex_unlock (&self->cancel_lock);
  __spin_unlock (&ss->lock);

  /* Increase the waiter reference count.  Relaxed MO is sufficient because
     we only need to synchronize when decrementing the reference count.
     We however need to have the mutex held to prevent concurrency with
     a pthread_cond_destroy.  */
  atomic_fetch_add_relaxed (&cond->__wrefs, 2);

  if (cancel)
    {
      /* Cancelled on entry.  Just leave the mutex locked. */
      mutex = NULL;

      __spin_lock (&ss->lock);
      /* Drop the HTL hook installed above (tail clear below also
	 runs, idempotently). */
      __pthread_mutex_lock (&self->cancel_lock);
      self->cancel_hook = NULL;
      self->cancel_hook_arg = NULL;
      __pthread_mutex_unlock (&self->cancel_lock);
    }
  else
    {
      /* Release MUTEX before blocking.  */
      __pthread_mutex_unlock (mutex);

      /* Block the thread.  */
      if (abstime != NULL)
	err = __pthread_timedblock (self, abstime, clock_id);
      else
	{
	  err = 0;
	  __pthread_block (self);
	}

      /* As it was done when enqueueing, prevent hurd_thread_cancel from
         suspending us while the condition lock is held.  */
      __spin_lock (&ss->lock);
      __pthread_spin_wait (&cond->__lock);
      if (self->prevp == NULL)
	/* Another thread removed us from the list of waiters, which means
	   a wakeup message has been sent.  It was either consumed while
	   we were blocking, or queued after we timed out and before we
	   acquired the condition lock, in which case the message queue
	   must be drained.  */
	drain = err ? 1 : 0;
      else
	{
	  /* We're still in the list of waiters.  No one attempted to wake us
	     up, i.e. we timed out.  */
	  __pthread_dequeue (self);
	  drain = 0;
	}
      __pthread_spin_unlock (&cond->__lock);

      if (drain)
	{
	  /* Whoever dequeued us sends one wakeup message, or finds our port
	     full, which means there is one: a receive which waits ends.  One
	     which does not wait misses a message the waker has not sent yet,
	     and our next block would take it for its own wakeup.

	     Not with SS->lock held, which hurd_thread_cancel takes to suspend
	     us.  Our cancel hooks only send to a queued thread, so they add
	     no message here; cancellation is seen by the flag checks below.  */
	  __spin_unlock (&ss->lock);
	  __pthread_block (self);
	  __spin_lock (&ss->lock);
	}
    }

  /* If destruction is pending (i.e., the wake-request flag is nonzero) and we
     are the last waiter (prior value of __wrefs was 1 << 1), then wake any
     threads waiting in pthread_cond_destroy.  Release MO to synchronize with
     these threads.  Don't bother clearing the wake-up request flag.  */
  if ((atomic_fetch_add_release (&cond->__wrefs, -2)) == 3)
    __gsync_wake (__mach_task_self (), (vm_offset_t) &cond->__wrefs, 0, 0);

  /* Clear both hooks; fold a racing pthread_cancel into
     `cancel'.  The hook cannot fire concurrently: pthread_cancel
     invokes it under cancel_lock, taken here under ss->lock. */
  ss->cancel_hook = NULL;
  __pthread_mutex_lock (&self->cancel_lock);
  self->cancel_hook = NULL;
  self->cancel_hook_arg = NULL;
  if (self->cancel_state == PTHREAD_CANCEL_ENABLE && self->cancel_pending)
    cancel = 1;
  __pthread_mutex_unlock (&self->cancel_lock);
  cancel |= ss->cancel;
  ss->cancel = 0;
  __spin_unlock (&ss->lock);

  if (mutex != NULL)
    /* Reacquire the mutex and return.  */
    lock_err = __pthread_mutex_lock (mutex);

  if (cancel)
    return EINTR;
  else if (lock_err != 0)
    /* A robust mutex whose owner has died, or which cannot be recovered, is to
       be reported, also when the wait has timed out.  */
    return lock_err;
  else if (err)
    {
      assert (err == ETIMEDOUT);
      return err;
    }

  return 0;
}
