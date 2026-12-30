/* Thread cancellation support.
   Copyright (C) 1995-2026 Free Software Foundation, Inc.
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

#include <hurd/signal.h>
#include <hurd/interrupt.h>
#include <assert.h>
#include <thread_state.h>
#include <lock-intern.h>	/* For `struct mutex'.  */
#include "set-hooks.h"


/* Run the victim's cancel hook, if any.  It is set by the hurd cond wait
   around its block, and is a nested function of that wait, living on its
   stack.  The wait clears it under ss->lock before it returns, so it has to
   be called with the lock held.  It takes the condition's lock, which the
   wait, too, takes after ss->lock.  */
static void
hurd_thread_cancel_run_hook (struct hurd_sigstate *ss)
{
  __spin_lock (&ss->lock);
  if (ss->cancel_hook)
    (*ss->cancel_hook) ();
  __spin_unlock (&ss->lock);
}

/* Held by the thread which cancels another one, while it suspends that and
   sees what it is doing.  Two threads which suspend each other would stay
   suspended, as each was to resume the other.  */
static struct mutex cancel_lock = MUTEX_INITIALIZER;
data_set_element (_hurd_fork_locks, cancel_lock);

/* Cancel THREAD, which is another thread than this one and has the signal
   state SS.  CANCEL_LOCK is held.  If THREAD is in an interruptible RPC, set
   *IN_RPC and leave the rest to interrupt_rpc: THREAD stays suspended then,
   and its critical section locked.  */
static error_t
cancel_other_thread (thread_t thread, struct hurd_sigstate *ss, int *in_rpc)
{
  struct machine_thread_all_state state;
  error_t err;

  *in_rpc = 0;

  /* Never warp a thread inside a critical section: suspending
     and rewriting its RPC state mid-section resumes it with
     locks/resources corrupted (libports pool threads hit this
     routinely; the old assert was compiled out).  Set the flag
     instead and let the victim notice at its next cancellation
     point.  The trylock tests and claims atomically: while
     held, the victim cannot enter a new section.  */
  if (! __spin_try_lock (&ss->critical_section_lock))
    {
      __spin_lock (&ss->lock);
      ss->cancel = 1;
      __spin_unlock (&ss->lock);
      hurd_thread_cancel_run_hook (ss);
      return 0;
    }
  __spin_lock (&ss->lock);
  err = __thread_suspend (thread);
  __spin_unlock (&ss->lock);

  if (! err)
    {
      /* Set the flag telling the thread its operation is being cancelled.  */
      ss->cancel = 1;

      /* Only warp a victim inside the interruptible RPC trap,
	 where aborting makes the RPC return EINTR and unwind
	 normally; elsewhere defer to the next cancellation point
	 (cond-wait victims are woken via the hook).  Window
	 mirrors _hurdsig_abort_rpcs; futex waits share the trap
	 (intr_port == task self) and stay deferred.  */
      {
	extern const void _hurd_intr_rpc_msg_about_to
	  attribute_hidden;
	extern const void _hurd_intr_rpc_msg_in_trap attribute_hidden;
	state.set = 0;
	if (! machine_get_basic_state (thread, &state))
	  {
	    __thread_resume (thread);
	    hurd_thread_cancel_run_hook (ss);
	    _hurd_critical_section_unlock (ss);
	    return 0;
	  }
	if (ss->intr_port == MACH_PORT_NULL
	    || ss->intr_port == __mach_task_self ()
	    || __spin_lock_locked (&ss->lock)
	    /* A victim which is blocked in the trap has its PC behind
	       it, just as one which has returned from it.  Which of
	       the two it is, and whether the server has to be told,
	       shows only in the result after thread_abort, so leave
	       that to _hurdsig_abort_rpcs: it aborts the victim first
	       and does not touch one which has returned.  */
	    || state.basic.PC < (uintptr_t) &_hurd_intr_rpc_msg_about_to
	    || state.basic.PC > (uintptr_t) &_hurd_intr_rpc_msg_in_trap)
	  {
	    /* Defer the warp; still wake a hook-registered wait
	       (hurd cond waits) so the victim observes the flag
	       instead of sleeping through the cancel.  The victim
	       is suspended here, and the hook contract is to be
	       callable then (cond dequeue + wakeup). */
	    __thread_resume (thread);
	    hurd_thread_cancel_run_hook (ss);
	    _hurd_critical_section_unlock (ss);
	    return 0;
	  }
      }

      *in_rpc = 1;
      return 0;
    }

  _hurd_critical_section_unlock (ss);
  return err;
}

/* Interrupt the RPC of THREAD, and let it go on.  CANCEL_LOCK is not held:
   before the server answers, it can have to cancel a thread of its own, and
   for that a server here may have to do the same.  Nobody suspends this thread
   meanwhile, as it is in a critical section.  */
static error_t
interrupt_rpc (thread_t thread, struct hurd_sigstate *ss)
{
  struct machine_thread_all_state state;
  int state_change;
  error_t err = 0;

  /* Interrupt any interruptible RPC now in progress.  */
  state.set = 0;
  _hurdsig_abort_rpcs (ss, 0, 0, &state, &state_change, NULL);
  if (state_change)
    err = __thread_set_state (thread, MACHINE_THREAD_STATE_FLAVOR,
			      (natural_t *) &state.basic,
			      MACHINE_THREAD_STATE_COUNT);

  /* The code being cancelled has a special wakeup function.
     Calling this should make the thread wake up and check the
     cancellation flag. */
  hurd_thread_cancel_run_hook (ss);

  /* Unlock its critical section before it runs, so that it can enter one.  */
  _hurd_critical_section_unlock (ss);
  __thread_resume (thread);
  return err;
}

error_t
hurd_thread_cancel (thread_t thread)
{
  struct hurd_sigstate *ss = _hurd_thread_sigstate (thread);
  error_t err;
  void *crit;
  int in_rpc;

  if (! ss)
    return EINVAL;
  if (ss == _hurd_self_sigstate ())
    {
      /* We are cancelling ourselves, so it is easy to succeed
	 quickly.  Since this function is not a cancellation point, we
	 just leave the flag set pending the next cancellation point
	 (hurd_check_cancel or RPC) and return success.  */
      ss->cancel = 1;
      return 0;
    }

  /* No signal handler may run on this thread while it has CANCEL_LOCK, as the
     handler could want it too.  Entering the critical section fails while
     another thread cancels this one.  That is over once CANCEL_LOCK is ours,
     so try again then.  */
  crit = _hurd_critical_section_lock ();
  __mutex_lock (&cancel_lock);
  if (crit == NULL)
    crit = _hurd_critical_section_lock ();
  err = cancel_other_thread (thread, ss, &in_rpc);
  __mutex_unlock (&cancel_lock);
  if (in_rpc)
    err = interrupt_rpc (thread, ss);
  _hurd_critical_section_unlock (crit);
  return err;
}


int
hurd_check_cancel (void)
{
  struct hurd_sigstate *ss = _hurd_self_sigstate ();
  int cancel;

  /* A thread inside a critical section must not take the cancel
     here: the section exists precisely because interrupted
     unwinding would corrupt its invariants, and asserting (then
     aborting through sigaction/sigprocmask, which re-lock this
     sigstate) self-deadlocks the whole process (observed: global
     sigstate lock stranded by a thread parked in abort's
     sigprocmask spin).  Leave the flag pending; it is consumed at
     the next cancellation point outside any section. */
  if (__spin_lock_locked (&ss->critical_section_lock))
    return 0;

  __spin_lock (&ss->lock);
  cancel = ss->cancel;
  ss->cancel = 0;
  __spin_unlock (&ss->lock);

  return cancel;
}
