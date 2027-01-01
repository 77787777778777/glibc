/* Copyright (C) 2000-2026 Free Software Foundation, Inc.
   This file is part of the GNU C Library.

   The GNU C Library is free software; you can redistribute it and/or
   modify it under the terms of the GNU Lesser General Public License as
   published by the Free Software Foundation; either version 2.1 of the
   License, or (at your option) any later version.

   The GNU C Library is distributed in the hope that it will be useful,
   but WITHOUT ANY WARRANTY; without even the implied warranty of
   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
   Lesser General Public License for more details.

   You should have received a copy of the GNU Lesser General Public
   License along with the GNU C Library; see the file COPYING.LIB.  If
   not, see <https://www.gnu.org/licenses/>.  */

#include <errno.h>
#include <pthread.h>
#include <time.h>

#include <shlib-compat.h>
#include <rt-libc.h>

#include "posix-timer.h"


/* Set timer TIMERID to VALUE, returning old value in OVLAUE.  */
int
__timer_settime (timer_t timerid, int flags, const struct itimerspec *value,
	         struct itimerspec *ovalue)
{
  struct timer_node *timer;
  struct thread_node *thread = NULL;
  struct timespec now;
  int need_wakeup = 0;
  int retval = -1;

  timer = timer_id2ptr (timerid);
  if (timer == NULL)
    {
      __set_errno (EINVAL);
      goto bail;
    }

  if (! valid_nanoseconds (value->it_interval.tv_nsec)
      || ! valid_nanoseconds (value->it_value.tv_nsec))
    {
      __set_errno (EINVAL);
      goto bail;
    }

  /* Negative seconds are no time, as Linux refuses them too.  A
     negative interval would make the timer thread subtract time for
     ever.  */
  if (value->it_interval.tv_sec < 0 || value->it_value.tv_sec < 0)
    {
      __set_errno (EINVAL);
      goto bail;
    }

  __pthread_mutex_lock (&__timer_mutex);

  /* One final check of timer validity; this one is possible only
     until we have the mutex, because it accesses the inuse flag.  The
     reference is taken after the check: a timer deleted while this call
     waited for the mutex must not be referenced, or giving that
     reference back would put its slot on the free list twice.  */

  if (! timer_valid(timer))
    {
      __set_errno (EINVAL);
      __pthread_mutex_unlock (&__timer_mutex);
      goto bail;
    }

  timer_addref (timer);

  if (ovalue != NULL)
    {
      ovalue->it_interval = timer->value.it_interval;

      if (timer->armed)
	{
	  __clock_gettime (timer->expiry_clock, &now);
	  timespec_sub (&ovalue->it_value, &timer->expirytime, &now);
	}
      else
	{
	  ovalue->it_value.tv_sec = 0;
	  ovalue->it_value.tv_nsec = 0;
	}
    }

  timer->value = *value;

  list_unlink_ip (&timer->links);
  timer->armed = 0;

  thread = timer->thread;

  /* A value of { 0, 0 } causes the timer to be stopped. */
  if (value->it_value.tv_sec != 0
      || __builtin_expect (value->it_value.tv_nsec != 0, 1))
    {
      if ((flags & TIMER_ABSTIME) != 0)
	{
	  /* The user specified the expiration time.  */
	  timer->expiry_clock = timer->clock;
	  timer->expirytime = value->it_value;
	}
      else
	{
	  timer->expiry_clock = CLOCK_MONOTONIC;
	  __clock_gettime (CLOCK_MONOTONIC, &now);
	  timespec_add (&timer->expirytime, &now, &value->it_value);
	}

      /* The new timer may be the next one due, wherever it lands in the
	 queue: wake up the thread.  */
      if (thread != NULL)
	{
	  /* The thread may have ended in a notification; start another on
	     its node so the timer has one.  */
	  if (! thread->exists
	      && __timer_thread_start (thread) < 0)
	    {
	      __set_errno (EAGAIN);
	      goto unlock_bail;
	    }
	  __timer_thread_queue_timer (thread, timer);
	  need_wakeup = 1;
	}
      timer->armed = 1;
    }

  retval = 0;

unlock_bail:
  timer_delref (timer);
  __pthread_mutex_unlock (&__timer_mutex);

bail:
  if (thread != NULL && need_wakeup)
    __timer_thread_wakeup (thread);

  return retval;
}
versioned_symbol (libc, __timer_settime, timer_settime, RT_IN_LIBC);
#if OTHER_SHLIB_COMPAT (librt, GLIBC_2_2, RT_IN_LIBC)
compat_symbol (librt, __timer_settime, timer_settime, GLIBC_2_2);
#endif
