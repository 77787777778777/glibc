/* Threads can exit while signals arrive.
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

#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <time.h>
#include <unistd.h>

#include <support/check.h>
#include <support/xsignal.h>
#include <support/xthread.h>
#include <support/xtime.h>

/* The signal thread interrupts a thread to run the handler.  It must not
   choose one which is gone by then.  */
enum { creators = 4, seconds = 5 };

static volatile bool done;
static volatile unsigned int handled;

/* Each creator has one thread at a time, and MAY_KILL says that it has not
   been joined.  */
static struct
{
  pthread_mutex_t lock;
  bool may_kill;
  pthread_t thread;
  unsigned int created;
} slots[creators];

static void
handler (int signo)
{
  __atomic_fetch_add (&handled, 1, __ATOMIC_RELAXED);
}

static void *
nothing (void *arg)
{
  return NULL;
}

static void *
create (void *arg)
{
  int i = (long int) arg;

  while (! done)
    {
      pthread_t thread = xpthread_create (NULL, nothing, NULL);

      xpthread_mutex_lock (&slots[i].lock);
      slots[i].thread = thread;
      slots[i].may_kill = true;
      xpthread_mutex_unlock (&slots[i].lock);

      /* With one processor, let the others run.  */
      sched_yield ();

      xpthread_mutex_lock (&slots[i].lock);
      slots[i].may_kill = false;
      xpthread_mutex_unlock (&slots[i].lock);
      xpthread_join (thread);
      ++slots[i].created;
    }
  return NULL;
}

/* Send signals for some time, to the process or to the threads.  */
static void
test (bool to_process)
{
  pthread_t threads[creators];
  struct timespec start, now;
  unsigned int sent = 0, created = 0;

  done = false;
  handled = 0;
  for (long int i = 0; i < creators; ++i)
    {
      slots[i].created = 0;
      xpthread_mutex_init (&slots[i].lock, NULL);
      threads[i] = xpthread_create (NULL, create, (void *) i);
    }

  xclock_gettime (CLOCK_MONOTONIC, &start);
  do
    {
      if (to_process)
	{
	  TEST_COMPARE (kill (getpid (), SIGUSR1), 0);
	  ++sent;
	}
      else
	for (int i = 0; i < creators; ++i)
	  {
	    xpthread_mutex_lock (&slots[i].lock);
	    if (slots[i].may_kill)
	      {
		TEST_COMPARE (pthread_kill (slots[i].thread, SIGUSR1), 0);
		++sent;
	      }
	    xpthread_mutex_unlock (&slots[i].lock);
	  }
      xclock_gettime (CLOCK_MONOTONIC, &now);
    }
  while (now.tv_sec - start.tv_sec < seconds);

  done = true;
  for (int i = 0; i < creators; ++i)
    {
      xpthread_join (threads[i]);
      created += slots[i].created;
      xpthread_mutex_destroy (&slots[i].lock);
    }
  printf ("%s: %u threads, %u signals, %u handled\n",
	  to_process ? "kill" : "pthread_kill", created, sent, handled);
  TEST_VERIFY (created > 0);
  TEST_VERIFY (sent > 0);
  /* The threads can all have been exiting when pthread_kill was called.  */
  if (to_process)
    TEST_VERIFY (handled > 0);
}

static int
do_test (void)
{
  xsignal (SIGUSR1, handler);
  test (true);
  test (false);
  return 0;
}

#include <support/test-driver.c>
