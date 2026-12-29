/* System dependent pthreads code.  Hurd version.
   Copyright (C) 2000-2026 Free Software Foundation, Inc.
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

#include <assert.h>
#include <stddef.h>
#include <stdint.h>

#include <mach.h>
#include <mach/mig_support.h>
#include <hurd/signal.h>

#include <lowlevellock.h>
#include <pt-internal.h>
#include <pthreadP.h>
#include <stackinfo.h>
#include <ldsodefs.h>
#include <register-atfork.h>
#include <dso_handle.h>

/* Structures of threads which have ended, see pt-alloc.c.  */
extern struct __pthread *__pthread_free_threads;
extern pthread_mutex_t __pthread_free_threads_lock;

/* Of the threads of the parent, only the one which called fork and the signal
   thread exist in the child.  Forget the others, and set the locks free which
   they may have held.  */
static void
reset_threads (void)
{
  struct __pthread *self = _pthread_self ();
  int i, n = GL (dl_pthread_num_threads);

  __pthread_total = 1;
  __pthread_once_generation += 4;

  /* They may have been waiting for us to end, or sending us a signal.  */
  self->cancel_lock = (pthread_mutex_t) PTHREAD_MUTEX_INITIALIZER;
  self->state_lock = (pthread_mutex_t) PTHREAD_MUTEX_INITIALIZER;
  self->state_cond = (pthread_cond_t) PTHREAD_COND_INITIALIZER;
  self->exit_lock = LLL_LOCK_INITIALIZER;

  /* The parent still has the robust mutexes which we had locked there.  */
  self->robust_head = NULL;

  /* A thread which holds this lock may just have made the last entry, but not
     have set it yet.  */
  if (__mach_rwlock_trywrlock (GL (dl_pthread_threads_lock)) != 0
      && GL (dl_pthread_threads)[n - 1] != self)
    GL (dl_pthread_threads)[n - 1] = NULL;
  for (i = 0; i < n; ++i)
    {
      struct __pthread *t = GL (dl_pthread_threads)[i];
      if (t != NULL && t != self && t->kernel_thread != _hurd_msgport_thread)
	GL (dl_pthread_threads)[i] = NULL;
    }
  __mach_rwlock_init (GL (dl_pthread_threads_lock));

  if (__pthread_mutex_trylock (&__pthread_free_threads_lock) == 0)
    __pthread_mutex_unlock (&__pthread_free_threads_lock);
  else
    {
      /* The list may be half changed.  */
      __pthread_free_threads_lock
	= (pthread_mutex_t) PTHREAD_MUTEX_INITIALIZER;
      __pthread_free_threads = NULL;
    }

  /* We may hold this one ourselves, if a destructor has called fork.  */
  if (__pthread_mutex_trylock (&__pthread_key_lock) == 0)
    __pthread_mutex_unlock (&__pthread_key_lock);
  else
    /* The next one who needs the lock initializes it.  */
    __pthread_key_once = (pthread_once_t) PTHREAD_ONCE_INIT;
}

/* This function is called from the Hurd-specific startup code.  It
   should return a new stack pointer for the main thread.  The caller
   will switch to this new stack before doing anything serious.  */
static void
_init_routine (void *stack)
{
  struct __pthread *thread;
  int err;
  pthread_attr_t attr, *attrp = 0;

  if (GL (dl_pthread_threads) != NULL)
    /* Already initialized */
    return;

  if (stack != NULL)
    {
      /* We are given a stack, use it.  */

      /* Get the stack area information */
      vm_address_t addr = (vm_address_t) stack;
      vm_size_t vm_size;
      vm_prot_t prot, max_prot;
      vm_inherit_t inherit;
      boolean_t is_shared;
      memory_object_name_t obj;
      vm_offset_t offset;

      if (__vm_region (__mach_task_self (), &addr,
		     &vm_size, &prot, &max_prot, &inherit, &is_shared,
		     &obj, &offset) == KERN_SUCCESS)
	__mach_port_deallocate (__mach_task_self (), obj);
      else
	{
	  /* Uh.  Assume at least a page.  */
	  vm_size = __vm_page_size;
#if _STACK_GROWS_DOWN
	  addr = (vm_address_t) stack - vm_size;
#else
	  addr = (vm_address_t) stack + vm_size;
#endif
	}

      /* Avoid allocating another stack */
      attrp = &attr;
      __pthread_attr_init (attrp);
      __pthread_attr_setstack (attrp, (void *) addr, vm_size);
    }

  /* Create the pthread structure for the main thread (i.e. us).  */
  err = __pthread_create_internal (&thread, attrp, 0, 0);
  assert_perror (err);

  /* XXX The caller copies the command line arguments and the environment
     to the new stack.  Pretend it wasn't allocated so that it remains
     valid if the main thread terminates.  */
  thread->stack = 0;
#if TLS_TCB_AT_TP
  thread->tcb = THREAD_SELF;
#elif TLS_DTV_AT_TP
  /* Assuming THREAD_SELF is implemented as subtracting TLS_PRE_TCB_SIZE
     from the value of a thread pointer regsiter, this should optimize
     down to simply reading that register.  */
  thread->tcb = (tcbhead_t *) (((char *) THREAD_SELF) + TLS_PRE_TCB_SIZE);
#else
# error "Either TLS_TCB_AT_TP or TLS_DTV_AT_TP must be defined"
#endif

#ifndef PAGESIZE
  __pthread_default_attr.__guardsize = __vm_page_size;
#endif

  /* Copy over the thread-specific state */
  assert (!__pthread_init_thread.thread_specifics);
  memcpy (&thread->static_thread_specifics,
          &__pthread_init_thread.static_thread_specifics,
          sizeof (thread->static_thread_specifics));

  ___pthread_self = thread;

  /* Decrease the number of threads, to take into account that the
     signal thread (which will be created by the glibc startup code
     when we return from here) shouldn't be seen as a user thread.  */
  __pthread_total--;

  __register_atfork (NULL, NULL, reset_threads, __dso_handle);

  /* Make MiG code thread aware.  */
  __mig_init (thread->stackaddr);
}

void
__pthread_initialize_minimal (void)
{
  _init_routine (__libc_stack_end);
}
