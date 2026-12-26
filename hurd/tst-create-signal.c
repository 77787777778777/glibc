/* Threads can be created while signals arrive.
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
#include <signal.h>
#include <stdio.h>
#include <time.h>
#include <unistd.h>

#include <support/check.h>
#include <support/xthread.h>
#include <support/xtime.h>

/* The more threads there are, the longer the signal thread goes through the
   list of their states, and that is when it met a new one.  This takes two
   processors.  */
enum { idle_threads = 64, seconds = 5 };

static pthread_barrier_t end;
static volatile int done;

static void *
idle (void *arg)
{
  xpthread_barrier_wait (&end);
  return NULL;
}

/* Signal 0 makes the signal thread look for pending signals of all
   threads.  */
static void *
send (void *arg)
{
  while (! done)
    TEST_COMPARE (kill (getpid (), 0), 0);
  return NULL;
}

static void *
nothing (void *arg)
{
  return NULL;
}

static int
do_test (void)
{
  pthread_t threads[idle_threads], sender;
  struct timespec start, now;
  unsigned int created = 0;

  xpthread_barrier_init (&end, NULL, idle_threads + 1);
  for (int i = 0; i < idle_threads; ++i)
    threads[i] = xpthread_create (NULL, idle, NULL);
  sender = xpthread_create (NULL, send, NULL);

  xclock_gettime (CLOCK_MONOTONIC, &start);
  do
    {
      xpthread_join (xpthread_create (NULL, nothing, NULL));
      ++created;
      xclock_gettime (CLOCK_MONOTONIC, &now);
    }
  while (now.tv_sec - start.tv_sec < seconds);
  printf ("%u threads created\n", created);

  done = 1;
  xpthread_join (sender);
  xpthread_barrier_wait (&end);
  for (int i = 0; i < idle_threads; ++i)
    xpthread_join (threads[i]);
  return 0;
}

#include <support/test-driver.c>
