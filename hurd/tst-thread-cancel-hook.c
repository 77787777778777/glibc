/* hurd_thread_cancel must not call the cancel hook of a condition wait which
   has returned: the hook is a function on that wait's stack.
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
   License along with the GNU C Library; if not, see
   <https://www.gnu.org/licenses/>.  */

#include <errno.h>
#include <hurd.h>
#include <hurd/signal.h>
#include <mach.h>
#include <pthread.h>
#include <semaphore.h>
#include <stdbool.h>
#include <unistd.h>
#include <support/check.h>
#include <support/xthread.h>

enum { rounds = 40 };

static pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cond = PTHREAD_COND_INITIALIZER;
static sem_t waiting;
static mach_port_t waiter_port;
static bool cancel_returned;

/* Overwrite the stack which the wait has just left with breakpoint
   instructions, and keep it so until hurd_thread_cancel has returned.  */
static void __attribute__ ((noinline))
reuse_stack (void)
{
  volatile unsigned char stack[16384];
  for (size_t i = 0; i < sizeof stack; ++i)
    stack[i] = 0xcc;
  while (!__atomic_load_n (&cancel_returned, __ATOMIC_ACQUIRE))
    ;
}

static void *
waiter (void *arg)
{
  bool critical = *(bool *) arg;
  void *lock = NULL;

  waiter_port = mach_thread_self ();
  xpthread_mutex_lock (&mutex);
  /* In a critical section hurd_thread_cancel takes another path.  */
  if (critical)
    lock = _hurd_critical_section_lock ();
  TEST_COMPARE (sem_post (&waiting), 0);
  int cancelled = pthread_hurd_cond_wait_np (&cond, &mutex);
  xpthread_mutex_unlock (&mutex);
  if (critical)
    _hurd_critical_section_unlock (lock);

  reuse_stack ();

  /* The wait saw the request, or it is still pending.  */
  TEST_VERIFY (cancelled || hurd_check_cancel ());
  return NULL;
}

static void *
canceller (void *arg)
{
  TEST_COMPARE (hurd_thread_cancel (waiter_port), 0);
  __atomic_store_n (&cancel_returned, true, __ATOMIC_RELEASE);
  return NULL;
}

static int
do_test (void)
{
  TEST_COMPARE (sem_init (&waiting, 0, 0), 0);
  for (int i = 0; i < rounds; ++i)
    {
      bool critical = i % 2 != 0;
      __atomic_store_n (&cancel_returned, false, __ATOMIC_RELEASE);
      pthread_t w = xpthread_create (NULL, waiter, &critical);
      while (sem_wait (&waiting) != 0)
	TEST_COMPARE (errno, EINTR);
      /* The waiter keeps the mutex until it is in the wait.  */
      xpthread_mutex_lock (&mutex);
      xpthread_mutex_unlock (&mutex);

      pthread_t c = xpthread_create (NULL, canceller, NULL);
      /* Wake the waiter while the canceller is on its way to the hook.  */
      usleep (50 * 1000);
      xpthread_cond_signal (&cond);

      xpthread_join (c);
      xpthread_join (w);
      TEST_COMPARE (mach_port_deallocate (mach_task_self (), waiter_port), 0);
    }
  return 0;
}

#define TIMEOUT 60
#include <support/test-driver.c>
