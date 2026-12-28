/* Threads which cancel each other at the same time must all go on.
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
#include <stdint.h>
#include <stdio.h>
#include <unistd.h>
#include <support/check.h>
#include <support/xthread.h>

#define TIMEOUT 60

enum { count = 8, rounds = 20000 };

static thread_t threads[count];
static int done[count];
static pthread_barrier_t barrier;

static void *
cancel_others (void *arg)
{
  int self = (int) (intptr_t) arg;

  threads[self] = hurd_thread_self ();
  xpthread_barrier_wait (&barrier);

  for (int i = 0; i < rounds; i++)
    {
      TEST_COMPARE (hurd_thread_cancel (threads[(self + 1 + i % (count - 1))
						% count]), 0);
      /* What the others asked for.  */
      hurd_check_cancel ();
      __atomic_store_n (&done[self], i + 1, __ATOMIC_RELAXED);
    }

  /* The last cancellations of the others can still come.  */
  xpthread_barrier_wait (&barrier);
  return NULL;
}

static void *
watch (void *arg)
{
  /* Say how far they came when the test is about to end by its limit.  */
  sleep (TIMEOUT - 5);
  for (int i = 0; i < count; i++)
    printf ("thread %d: %d of %d rounds\n", i,
	    __atomic_load_n (&done[i], __ATOMIC_RELAXED), rounds);
  fflush (stdout);
  return NULL;
}

static int
do_test (void)
{
  pthread_t thr[count];

  xpthread_barrier_init (&barrier, NULL, count);
  xpthread_create (NULL, watch, NULL);
  for (int i = 0; i < count; i++)
    thr[i] = xpthread_create (NULL, cancel_others, (void *) (intptr_t) i);
  for (int i = 0; i < count; i++)
    xpthread_join (thr[i]);
  return 0;
}

#include <support/test-driver.c>
