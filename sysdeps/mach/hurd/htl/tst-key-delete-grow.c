/* Test pthread_key_delete while the tables of other threads grow.
   Copyright (C) 2027 Free Software Foundation, Inc.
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

/* pthread_key_delete removes the value of the key from the table of every
   thread, and a thread gets a larger table, with a copy of its values, when
   it sets the value of a key with a higher number.  A value that is removed
   while it is copied must not come back: a new key with the same number has
   to be NULL in every thread.

   One thread after the other lets its table grow twice; while the second,
   large copy is made, the main thread deletes a key for which the thread
   has a value, each time a little later.  */

#include <malloc.h>
#include <pthread.h>
#include <sched.h>
#include <stdatomic.h>
#include <stdio.h>
#include <time.h>

#include <support/check.h>
#include <support/xthread.h>

#define NKEYS 16384		/* as many as the C library has room for */
#define LARGE (NKEYS / 4 - 1)	/* the number for the first large table */
#define LARGER (NKEYS - 1)	/* and for the next one */
#define ROUNDS 2000
#define STEPS 100
#define STEP_NS 4000

/* pthread_key_create looks for numbers that are free again only when more
   than an eighth of all are.  */
#define NFREE (NKEYS / 8 + 1)

static pthread_key_t keys[NKEYS];
static int value;
static atomic_int growing;
static pthread_barrier_t new_key;

static void *
thread (void *arg)
{
  TEST_COMPARE (pthread_setspecific (keys[0], &value), 0);
  TEST_COMPARE (pthread_setspecific (keys[LARGE], &value), 0);
  atomic_store (&growing, 1);
  TEST_COMPARE (pthread_setspecific (keys[LARGER], &value), 0);

  xpthread_barrier_wait (&new_key);
  return pthread_getspecific (keys[0]);
}

static long
now_ns (void)
{
  struct timespec ts;

  TEST_COMPARE (clock_gettime (CLOCK_MONOTONIC, &ts), 0);
  return ts.tv_sec * 1000000000L + ts.tv_nsec;
}

static void
delete_others (void)
{
  for (int i = 1; i <= NFREE; i++)
    TEST_COMPARE (pthread_key_delete (keys[i]), 0);
}

static int
do_test (void)
{
  int kept = 0;

  /* Each table gets a mapping of its own.  Otherwise malloc would make it
     larger where it is, without a copy, when the memory behind it is
     free.  */
  TEST_COMPARE (mallopt (M_MMAP_THRESHOLD, 32768), 1);

  xpthread_barrier_init (&new_key, NULL, 2);
  for (int i = 0; i < NKEYS; i++)
    {
      TEST_COMPARE (pthread_key_create (&keys[i], NULL), 0);
      TEST_COMPARE (keys[i], i);
    }
  delete_others ();

  for (int round = 0; round < ROUNDS; round++)
    {
      pthread_t other;
      long start;

      atomic_store (&growing, 0);
      other = xpthread_create (NULL, thread, NULL);
      while (!atomic_load (&growing))
	sched_yield ();
      start = now_ns ();
      while (now_ns () - start < (round % STEPS) * (long) STEP_NS)
	;
      TEST_COMPARE (pthread_key_delete (keys[0]), 0);

      /* The new key has the lowest free number, that of the old one.  */
      TEST_COMPARE (pthread_key_create (&keys[0], NULL), 0);
      TEST_COMPARE (keys[0], 0);
      xpthread_barrier_wait (&new_key);
      if (xpthread_join (other) != NULL)
	kept++;

      /* So that it is the lowest free number the next time, too.  */
      for (int i = 1; i <= NFREE; i++)
	{
	  TEST_COMPARE (pthread_key_create (&keys[i], NULL), 0);
	  TEST_COMPARE (keys[i], i);
	}
      delete_others ();
    }

  printf ("the value of a deleted key came back in %d of %d rounds\n",
	  kept, ROUNDS);
  TEST_COMPARE (kept, 0);
  return 0;
}

#define TIMEOUT 120
#include <support/test-driver.c>
