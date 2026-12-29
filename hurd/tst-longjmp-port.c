/* Test system calls after longjmp out of a signal handler.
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
#include <setjmp.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#include <support/check.h>
#include <support/support.h>
#include <support/xsignal.h>
#include <support/xthread.h>
#include <support/xunistd.h>

static volatile char *page;	/* Without access.  */
static sigjmp_buf env;

static void
handler (int sig)
{
  siglongjmp (env, 1);
}

/* A jump out of the handler gives up the reply ports of the handler and of
   the thread.  A fault needs neither.  So there is no port left when the
   second fault comes.  */
static void *
jump (void *closure)
{
  static volatile int i;

  for (i = 0; i < 3; ++i)
    {
      volatile int j;

      for (j = 0; j <= i; ++j)
	if (sigsetjmp (env, 1) == 0)
	  *page = 1;

      /* Print it later: that is a system call, too.  */
      int ret = access ("/", F_OK);
      int err = errno;
      printf ("%d jumps, then access: %s\n", i + 1,
	      ret == 0 ? "right" : strerror (err));
      TEST_COMPARE (ret, 0);
    }
  return NULL;
}

static int
do_test (void)
{
  const size_t size = 2 * SIGSTKSZ;
  const stack_t altstack = { .ss_sp = xmalloc (size), .ss_size = size };
  struct sigaction sa = { .sa_handler = handler };

  page = xmmap (NULL, getpagesize (), PROT_NONE,
		MAP_PRIVATE | MAP_ANONYMOUS, -1);
  TEST_COMPARE (sigaltstack (&altstack, NULL), 0);

  /* The main thread, with the alternate stack and without.  */
  sa.sa_flags = SA_ONSTACK;
  xsigaction (SIGSEGV, &sa, NULL);
  xsigaction (SIGBUS, &sa, NULL);
  jump (NULL);
  sa.sa_flags = 0;
  xsigaction (SIGSEGV, &sa, NULL);
  xsigaction (SIGBUS, &sa, NULL);
  jump (NULL);

  /* A new thread, which has not made any call yet.  */
  xpthread_join (xpthread_create (NULL, jump, NULL));
  return 0;
}

#include <support/test-driver.c>
