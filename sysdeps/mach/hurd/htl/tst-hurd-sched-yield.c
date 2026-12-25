/* Threads which yield in a loop must let a thread of a worse priority run.
   It may be the one which has what they are waiting for.  If they only pass
   the processor among themselves, it waits until the scheduler has worsened
   their priorities, which takes about a second.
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

#include <mach.h>
#include <pthread.h>
#include <sched.h>
#include <semaphore.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <threads.h>
#include <time.h>
#include <unistd.h>
#include <support/check.h>
#include <support/timespec.h>
#include <support/xthread.h>
#include <support/xtime.h>

/* The thread of the worse priority sleeps SLEEP_MS and then needs the
   processor to set the flag which the others wait for.  It should get it
   within a few scheduler ticks of 10 ms; it gets it after about a second if
   the yielding threads keep the processor among themselves.  LIMIT_MS lies an
   order of magnitude from each, and the median of the rounds is compared with
   it, so that one stall of a loaded machine does not count.  */
enum { rounds = 5, sleep_ms = 50, limit_ms = 100 };

static void (*yield) (void);
static atomic_int flag;
static sem_t ready;
static double waited_ms;

static void
yield_sched (void)
{
  TEST_COMPARE (sched_yield (), 0);
}

static double
ms_since (struct timespec start)
{
  struct timespec now = xclock_now (CLOCK_MONOTONIC);
  return support_timespec_ns (timespec_sub (now, start)) / 1e6;
}

static void *
spinner (void *arg)
{
  while (!atomic_load (&flag))
    yield ();
  return NULL;
}

static void *
holder (void *arg)
{
  /* Give ourselves a worse priority (a larger number) than the yielding
     threads have.  Lowering one's own priority needs no privilege.  */
  mach_port_t self = mach_thread_self ();
  struct thread_basic_info info;
  mach_msg_type_number_t count = THREAD_BASIC_INFO_COUNT;
  TEST_COMPARE (thread_info (self, THREAD_BASIC_INFO, (thread_info_t) &info,
			     &count), KERN_SUCCESS);
  TEST_COMPARE (thread_priority (self, info.base_priority + 5, FALSE),
		KERN_SUCCESS);
  mach_port_deallocate (mach_task_self (), self);

  struct timespec start = xclock_now (CLOCK_MONOTONIC);
  TEST_COMPARE (sem_post (&ready), 0);
  nanosleep (&(struct timespec) { .tv_nsec = sleep_ms * 1000000 }, NULL);
  waited_ms = ms_since (start) - sleep_ms;
  atomic_store (&flag, 1);
  return NULL;
}

static int
compare_double (const void *a, const void *b)
{
  double x = *(const double *) a, y = *(const double *) b;
  return x < y ? -1 : x > y;
}

static void
check (const char *name, void (*how) (void), int nspinners)
{
  double waited[rounds];
  pthread_t spinners[nspinners];

  yield = how;
  for (int i = 0; i < rounds; ++i)
    {
      atomic_store (&flag, 0);
      pthread_t h = xpthread_create (NULL, holder, NULL);
      TEST_COMPARE (sem_wait (&ready), 0);
      for (int k = 0; k < nspinners; ++k)
	spinners[k] = xpthread_create (NULL, spinner, NULL);
      xpthread_join (h);
      for (int k = 0; k < nspinners; ++k)
	xpthread_join (spinners[k]);
      waited[i] = waited_ms;
    }

  qsort (waited, rounds, sizeof waited[0], compare_double);
  printf ("%s: waited ms: least %.0f, median %.0f, most %.0f\n",
	  name, waited[0], waited[rounds / 2], waited[rounds - 1]);
  TEST_VERIFY (waited[rounds / 2] < limit_ms);
}

static int
do_test (void)
{
  /* A thread cannot be bound to one processor here, so start more yielding
     threads than there are processors: whichever yields, another of them is
     then waiting for the processor as well.  */
  int nspinners = sysconf (_SC_NPROCESSORS_ONLN) + 2;
  printf ("%d yielding threads\n", nspinners);
  TEST_COMPARE (sem_init (&ready, 0, 0), 0);

  check ("sched_yield", yield_sched, nspinners);
  check ("thrd_yield", thrd_yield, nspinners);
  return 0;
}

/* Failing rounds take about a second each.  */
#define TIMEOUT 60
#include <support/test-driver.c>
