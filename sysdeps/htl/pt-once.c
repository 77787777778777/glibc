/* pthread_once.  Generic version.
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
#include <atomic.h>
#include <lowlevellock.h>

#include <pt-internal.h>
#include <shlib-compat.h>

/* The member __run of a control is 0 if the routine has not run yet, ONCE_DONE
   if it has, and ONCE_RUNS with the generation of the process while a thread
   runs it.  A child of a fork has another generation than its parent.  So it
   can tell that a thread of the parent has begun to run the routine, which
   does not exist in the child, and that the routine has to run once more.  */
enum { ONCE_DONE = 1, ONCE_RUNS = 2 };

unsigned int __pthread_once_generation;

static void
clear_once_control (void *arg)
{
  pthread_once_t *once_control = arg;
  atomic_store_relaxed (&once_control->__run, 0);
  lll_wake (once_control->__run, GSYNC_BROADCAST);
}

int
__pthread_once (pthread_once_t *once_control, void (*init_routine) (void))
{
  ASSERT_TYPE_SIZE (pthread_once_t, __SIZEOF_PTHREAD_ONCE_T);

  int run = atomic_load_acquire (&once_control->__run);
  while (run != ONCE_DONE)
    {
      int runs = __pthread_once_generation | ONCE_RUNS;

      if (run == runs)
	{
	  /* Another thread runs the routine.  */
	  lll_wait (once_control->__run, run, LLL_PRIVATE);
	  run = atomic_load_acquire (&once_control->__run);
	}
      else if (atomic_compare_exchange_weak_acquire (&once_control->__run,
						     &run, runs))
	{
	  pthread_cleanup_push (clear_once_control, once_control);
	  init_routine ();
	  pthread_cleanup_pop (0);

	  atomic_store_release (&once_control->__run, ONCE_DONE);
	  lll_wake (once_control->__run, GSYNC_BROADCAST);
	  break;
	}
    }

  return 0;
}
libc_hidden_def (__pthread_once)
versioned_symbol (libc, __pthread_once, pthread_once, GLIBC_2_42);

#if OTHER_SHLIB_COMPAT (libpthread, GLIBC_2_12, GLIBC_2_42)
compat_symbol (libpthread, __pthread_once, pthread_once, GLIBC_2_41);
#endif
#if OTHER_SHLIB_COMPAT (libpthread, GLIBC_2_12, GLIBC_2_42)
compat_symbol (libpthread, __pthread_once, pthread_once, GLIBC_2_12);
#endif
