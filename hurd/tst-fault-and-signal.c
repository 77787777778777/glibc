/* Test page faults that a handler repairs in a thread that gets signals.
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

/* One thread writes to a page that it has made read-only, and its handler
   of SIGSEGV makes the page writable again, as programs do that watch
   which pages are written.  Another thread sends it SIGUSR1 all the time.
   Each fault must come to the handler once, and the process must neither
   end nor hang.

   Then threads fault all the time, until the handler of SIGUSR1 jumps out
   of the fault and the thread ends.  */

#include <pthread.h>
#include <sched.h>
#include <setjmp.h>
#include <signal.h>
#include <stdio.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

#include <support/check.h>
#include <support/xsignal.h>
#include <support/xthread.h>
#include <support/xunistd.h>

enum { run_seconds = 5 };

static char *page;
static size_t page_size;

static volatile unsigned int faults;
static volatile unsigned int repairs;
static volatile unsigned int sent;
static volatile unsigned int handled;

static int stop_sender;
static int stop_writer;

static void
segv_handler (int sig)
{
  repairs++;
  if (mprotect (page, page_size, PROT_READ | PROT_WRITE) != 0)
    _exit (1);
}

static void
usr1_handler (int sig)
{
  handled++;
}

static void *
writer (void *arg)
{
  while (!__atomic_load_n (&stop_writer, __ATOMIC_RELAXED))
    {
      xmprotect (page, page_size, PROT_READ);
      *(volatile char *) page = 1;
      faults++;
    }
  return NULL;
}

static void *
sender (void *arg)
{
  pthread_t *target = arg;

  while (!__atomic_load_n (&stop_sender, __ATOMIC_RELAXED))
    {
      TEST_COMPARE (pthread_kill (*target, SIGUSR1), 0);
      sent++;
    }
  return NULL;
}

static void
test_repair (void)
{
  struct sigaction sa = { .sa_handler = segv_handler };
  pthread_t writing, sending;

  xsigaction (SIGSEGV, &sa, NULL);
  sa.sa_handler = usr1_handler;
  xsigaction (SIGUSR1, &sa, NULL);

  writing = xpthread_create (NULL, writer, NULL);
  sending = xpthread_create (NULL, sender, &writing);
  sleep (run_seconds);

  /* The writer must not end while it gets signals.  */
  __atomic_store_n (&stop_sender, 1, __ATOMIC_RELAXED);
  xpthread_join (sending);
  __atomic_store_n (&stop_writer, 1, __ATOMIC_RELAXED);
  xpthread_join (writing);

  printf ("info: %u faults, %u repaired; %u signals sent, %u handled\n",
	  faults, repairs, sent, handled);
  TEST_COMPARE (repairs, faults);
  TEST_VERIFY (faults > 0);
  TEST_VERIFY (handled > 0);
  TEST_VERIFY (handled <= sent);
}

static sigjmp_buf out;
static volatile int is_out;

static void
ignore_handler (int sig)
{
  faults++;
}

static void
leave_handler (int sig)
{
  if (!is_out)
    {
      is_out = 1;
      siglongjmp (out, 1);
    }
}

static void *
reader (void *arg)
{
  sigset_t usr1;

  sigemptyset (&usr1);
  sigaddset (&usr1, SIGUSR1);
  if (sigsetjmp (out, 1) == 0)
    {
      xpthread_sigmask (SIG_UNBLOCK, &usr1, NULL);
      while (1)
	*(volatile char *) page;
    }
  return NULL;
}

static void
test_end (void)
{
  struct sigaction sa = { .sa_handler = ignore_handler };
  time_t end = time (NULL) + run_seconds;
  unsigned int threads = 0;
  sigset_t usr1;

  xmprotect (page, page_size, PROT_NONE);

  /* SIGUSR1 may only interrupt the instruction that faults.  */
  sigemptyset (&usr1);
  sigaddset (&usr1, SIGUSR1);
  xpthread_sigmask (SIG_BLOCK, &usr1, NULL);
  sa.sa_mask = usr1;
  xsigaction (SIGSEGV, &sa, NULL);
  sigemptyset (&sa.sa_mask);
  sa.sa_handler = leave_handler;
  xsigaction (SIGUSR1, &sa, NULL);

  for (; time (NULL) < end; threads++)
    {
      pthread_t reading;

      is_out = 0;
      faults = 0;
      reading = xpthread_create (NULL, reader, NULL);
      while (faults == 0)
	sched_yield ();
      /* More than one, so that the signal thread is busy while the thread
	 ends.  */
      for (int i = 0; i < 8; i++)
	TEST_COMPARE (pthread_kill (reading, SIGUSR1), 0);
      xpthread_join (reading);
    }

  printf ("info: %u threads ended\n", threads);
  TEST_VERIFY (threads > 0);
}

static int
do_test (void)
{
  page_size = xsysconf (_SC_PAGESIZE);
  page = xmmap (NULL, page_size, PROT_READ | PROT_WRITE,
		MAP_PRIVATE | MAP_ANONYMOUS, -1);

  test_repair ();
  test_end ();

  return 0;
}

#include <support/test-driver.c>
