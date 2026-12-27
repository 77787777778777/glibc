/* Test that pthread_cancel leaves a thread alone which is about to exit.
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

/* The canceled thread runs on while pthread_cancel is at work.  It may exit,
   disable cancellation, or return from a cancellation point meanwhile.  */

#include <fcntl.h>
#include <pthread.h>
#include <sched.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

#include <support/check.h>
#include <support/xthread.h>
#include <support/xunistd.h>

enum { THREADS = 3, SECONDS = 2 };

/* What the canceled thread does.  */
enum mode { mode_exit, mode_disable, mode_read, modes };
static const char *const names[modes] = { "exit", "disable", "read" };

struct target
{
  enum mode mode;
  /* The thread has started.  */
  bool ready;
  /* The thread must not be canceled now.  */
  bool protected;
};

static int null_fd;
static struct timespec deadline;

/* A thread which ends twice could end the process, with status 0.  */
static bool finished;

static void
at_exit (void)
{
  if (!finished)
    {
      puts ("error: the process ended too early");
      fflush (stdout);
      _exit (EXIT_FAILURE);
    }
}

static void
spin (unsigned int n)
{
  for (volatile unsigned int i = 0; i < n; i++)
    ;
}

static void *
target_thread (void *arg)
{
  struct target *t = arg;
  char c;

  if (t->mode != mode_read)
    TEST_COMPARE (pthread_setcanceltype (PTHREAD_CANCEL_ASYNCHRONOUS, NULL),
		  0);
  __atomic_store_n (&t->ready, true, __ATOMIC_RELEASE);

  switch (t->mode)
    {
    case mode_disable:
      pthread_setcancelstate (PTHREAD_CANCEL_DISABLE, NULL);
      __atomic_store_n (&t->protected, true, __ATOMIC_RELAXED);
      spin (2000);
      __atomic_store_n (&t->protected, false, __ATOMIC_RELAXED);
      pthread_setcancelstate (PTHREAD_CANCEL_ENABLE, NULL);
      break;

    case mode_read:
      for (int i = 0; i < 4; i++)
	{
	  if (read (null_fd, &c, 1) != 0)
	    FAIL_EXIT1 ("read: %m");
	  __atomic_store_n (&t->protected, true, __ATOMIC_RELAXED);
	  spin (2000);
	  __atomic_store_n (&t->protected, false, __ATOMIC_RELAXED);
	}
      break;

    default:
      break;
    }
  return NULL;
}

struct result
{
  enum mode mode;
  unsigned int threads;
  unsigned int canceled;
  unsigned int wrong;
};

static void *
cancel_threads (void *arg)
{
  struct result *r = arg;
  struct timespec now;

  do
    {
      struct target t = { .mode = r->mode };
      pthread_t thr = xpthread_create (NULL, target_thread, &t);

      while (!__atomic_load_n (&t.ready, __ATOMIC_ACQUIRE))
	sched_yield ();
      spin (r->threads % 64 * 100);
      xpthread_cancel (thr);

      void *status = xpthread_join (thr);
      if (status == PTHREAD_CANCELED)
	r->canceled++;
      else
	TEST_VERIFY (status == NULL);
      if (t.protected)
	r->wrong++;
      r->threads++;

      clock_gettime (CLOCK_MONOTONIC, &now);
    }
  while (now.tv_sec < deadline.tv_sec
	 || (now.tv_sec == deadline.tv_sec
	     && now.tv_nsec < deadline.tv_nsec));
  return NULL;
}

static int
do_test (void)
{
  null_fd = xopen ("/dev/null", O_RDONLY, 0);
  TEST_COMPARE (atexit (at_exit), 0);

  for (enum mode mode = 0; mode < modes; mode++)
    {
      pthread_t thr[THREADS];
      struct result r[THREADS] = { };
      unsigned int threads = 0, canceled = 0, wrong = 0;

      clock_gettime (CLOCK_MONOTONIC, &deadline);
      deadline.tv_sec += SECONDS;
      for (int i = 0; i < THREADS; i++)
	{
	  r[i].mode = mode;
	  thr[i] = xpthread_create (NULL, cancel_threads, &r[i]);
	}
      for (int i = 0; i < THREADS; i++)
	{
	  xpthread_join (thr[i]);
	  threads += r[i].threads;
	  canceled += r[i].canceled;
	  wrong += r[i].wrong;
	}
      printf ("%s: %u threads, %u canceled, %u where it must not happen\n",
	      names[mode], threads, canceled, wrong);
      TEST_COMPARE (wrong, 0);
    }

  finished = true;
  return 0;
}

#include <support/test-driver.c>
