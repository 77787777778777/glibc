/* Cancel a thread.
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
#include <sched.h>
#include <hurd/signal.h>
#include <lowlevellock.h>

#include <pt-internal.h>
#include <pthreadP.h>

static void
call_exit (void)
{
  __pthread_exit (0);
}

int
__pthread_do_cancel (struct __pthread *p, void *hurd_critical)
{
  struct __pthread *self = _pthread_self ();
  mach_port_t ktid;
  int me;

  assert (p->cancel_pending == 1);
  assert (p->cancel_state == PTHREAD_CANCEL_ENABLE);

  __pthread_mutex_unlock (&p->cancel_lock);
  if (p == self)
    _hurd_critical_section_unlock (hurd_critical);

  ktid = __mach_thread_self ();
  me = p->kernel_thread == ktid;
  __mach_port_deallocate (__mach_task_self (), ktid);

  if (me)
    call_exit ();
  else
    {
      error_t err;
      struct hurd_sigstate *ss;
      void *crit;

      /* P runs on since CANCEL_LOCK was released.  Stop it at a place where it
	 holds no lock of ours.  */
      while (1)
	{
	  /* The signal state of P and its kernel thread stay as long as we hold
	     EXIT_LOCK and EXITING is not set.  */
	  crit = _hurd_critical_section_lock ();
	  lll_lock (p->exit_lock, LLL_PRIVATE);
	  if (p->exiting)
	    {
	      lll_unlock (p->exit_lock, LLL_PRIVATE);
	      _hurd_critical_section_unlock (crit);
	      return 0;
	    }
	  ss = _hurd_thread_sigstate (p->kernel_thread);

	  /* Only one thread at a time may stop others, or two could stop each
	     other.  fork and the signal thread hold this lock then, too.  */
	  __mutex_lock (&_hurd_siglock);
	  err = __thread_suspend (p->kernel_thread);
	  assert_perror (err);

	  /* Do not wait for a lock now, P could be the one that holds it.  With
	     SS->lock the signal thread leaves P alone.  */
	  if (__spin_try_lock (&_hurd_global_sigstate->lock))
	    {
	      if (__spin_try_lock (&ss->lock))
		{
		  if (! __spin_lock_locked (&ss->critical_section_lock))
		    break;
		  __spin_unlock (&ss->lock);
		}
	      __spin_unlock (&_hurd_global_sigstate->lock);
	    }

	  err = __thread_resume (p->kernel_thread);
	  assert_perror (err);
	  __mutex_unlock (&_hurd_siglock);
	  lll_unlock (p->exit_lock, LLL_PRIVATE);
	  _hurd_critical_section_unlock (crit);
	  __sched_yield ();
	}

      /* Meanwhile P may have disabled cancellation, returned from a
	 cancellation point, or begun to exit.  Then it must not be interrupted,
	 and the request stays pending.  P changes these members in critical
	 sections only, so it is not in the middle of that.  */
      if (p->cancel_state == PTHREAD_CANCEL_ENABLE
	  && p->cancel_type == PTHREAD_CANCEL_ASYNCHRONOUS
	  && p->cancel_pending == 1)
	{
	  err = __thread_abort (p->kernel_thread);
	  assert_perror (err);

	  err = __thread_set_pcsptp (p->kernel_thread,
				     1, (void *) call_exit, 0, 0, 0, 0);
	  assert_perror (err);
	}

      __spin_unlock (&ss->lock);
      __spin_unlock (&_hurd_global_sigstate->lock);
      err = __thread_resume (p->kernel_thread);
      assert_perror (err);

      __mutex_unlock (&_hurd_siglock);
      lll_unlock (p->exit_lock, LLL_PRIVATE);
      _hurd_critical_section_unlock (crit);
    }

  return 0;
}
