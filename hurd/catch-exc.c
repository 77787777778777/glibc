/* Copyright (C) 1994-2026 Free Software Foundation, Inc.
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

#include <mach/exc_server.h>
#include <hurd/signal.h>
#include <assert.h>

/* Called by the microkernel when a thread gets an exception.  */

kern_return_t
_S_catch_exception_raise (mach_port_t port,
			  thread_t thread,
			  task_t task,
#ifdef EXC_MASK_ALL		/* New interface flavor.  */
			  exception_type_t exception,
			  exception_data_t code,
			  mach_msg_type_number_t codeCnt
#else				/* Vanilla Mach 3.0 interface.  */
			  integer_t exception,
			  integer_t code, long_integer_t subcode
#endif
			  )
{
  error_t err;
  struct hurd_sigstate *ss;
  int signo;
  struct hurd_signal_detail d;

  if (task != __mach_task_self ())
    /* The sender wasn't the kernel.  */
    return EPERM;

  d.exc = exception;
#ifdef EXC_MASK_ALL
  assert (codeCnt >= 2);
  d.exc_code = code[0];
  d.exc_subcode = code[1];
#else
  d.exc_code = code;
  d.exc_subcode = subcode;
#endif

  /* Call the machine-dependent function to translate the Mach exception
     codes into a signal number and subcode.  */
  _hurd_exception2signal (&d, &signo);

  if (_hurdsig_exc_abandoned)
    {
      /* THREAD runs: it was aborted after it had raised the exception, to
	 run the handler of another signal for instance.  It executes the
	 instruction again, and when that still fails, there is another
	 exception.  Only a trap does not come again.  The thread can also
	 have ended by now.  */
      if (signo != SIGTRAP || ! MACH_PORT_VALID (thread))
	goto done;
      d.exc = 0;
    }

  /* Find the sigstate structure for the faulting thread.  */
  ss = _hurd_thread_sigstate (thread);

  if (! _hurdsig_exc_abandoned && __spin_lock_locked (&ss->lock))
    {
      /* Loser.  The thread faulted with its sigstate lock held.  Its
	 sigstate data is now suspect.  So we reset the parts of it which
	 could cause trouble for the signal thread.  Anything else
	 clobbered therein will just hose this user thread, but it's
	 faulting already.

	 This is almost certainly a library bug: unless random memory
	 clobberation caused the sigstate lock to gratuitously appear held,
	 no code should do anything that can fault while holding the
	 sigstate lock.  */

      /* Snapshot the wrapper records before force-unlocking:
	 ss->lock is released below, after which a waiter can take
	 it and rewrite the records.  The faulting thread is parked
	 in exception delivery and cannot run or unlock until we
	 reply, so anything it still owns is stranded. */
      {
	mach_port_t faulting_global_owner = ss->global_owner;
	unsigned int faulting_lgh = ss->lock_global_held;
	__spin_unlock (&ss->critical_section_lock);
	ss->context = NULL;
	__spin_unlock (&ss->lock);

	/* Clear the global lock only when the faulting thread is
	   provably its holder (global_owner == thread, recorded
	   under ss->lock by the wrapper).  The NULL-owner fallback
	   covers global acquired but the recording store interrupted;
	   that warp is deferred by hurd_thread_cancel's debug_owner
	   test.  Clearing on lock_global_held alone would free a
	   live holder's lock; not clearing wedges the signal thread.  */
	if ((faulting_global_owner == thread
	     || (faulting_global_owner == MACH_PORT_NULL
		 && faulting_lgh
		 && ss->debug_owner == thread))
	    && __spin_lock_locked (&_hurd_global_sigstate->lock))
	  {
	    ss->lock_global_held = 0;
	    ss->global_owner = MACH_PORT_NULL;
	    ss->debug_owner = MACH_PORT_NULL;
	    __spin_unlock (&_hurd_global_sigstate->lock);
	  }
      }
    }

  /* Post the signal.  */
  _hurd_internal_post_signal (ss, signo, &d,
			      MACH_PORT_NULL, MACH_MSG_TYPE_PORT_SEND,
			      0);

 done:
  err = __mach_port_deallocate (__mach_task_self (), task);
  assert_perror (err);
  if (MACH_PORT_VALID (thread))
    {
      err = __mach_port_deallocate (__mach_task_self (), thread);
      assert_perror (err);
    }

  return KERN_SUCCESS;
}

#ifdef EXC_MASK_ALL
/* XXX New interface flavor has additional RPCs that we could be using
   instead.  These RPCs roll a thread_get_state/thread_set_state into
   the message, so the signal thread ought to use these to save some calls.
 */
kern_return_t
_S_catch_exception_raise_state (mach_port_t port,
				exception_type_t exception,
				exception_data_t code,
				mach_msg_type_number_t codeCnt,
				int *flavor,
				thread_state_t old_state,
				mach_msg_type_number_t old_stateCnt,
				thread_state_t new_state,
				mach_msg_type_number_t *new_stateCnt)
{
  abort ();
  return KERN_FAILURE;
}

kern_return_t
_S_catch_exception_raise_state_identity (mach_port_t exception_port,
					 thread_t thread,
					 task_t task,
					 exception_type_t exception,
					 exception_data_t code,
					 mach_msg_type_number_t codeCnt,
					 int *flavor,
					 thread_state_t old_state,
					 mach_msg_type_number_t old_stateCnt,
					 thread_state_t new_state,
					 mach_msg_type_number_t *new_stateCnt)
{
  abort ();
  return KERN_FAILURE;
}
#endif
