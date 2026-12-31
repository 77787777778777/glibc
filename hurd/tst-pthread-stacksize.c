/* The stack size bounds of the thread attributes.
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

/* POSIX demands a thread stack size of at least PTHREAD_STACK_MIN, that
   sysconf names it, and EINVAL from pthread_attr_setstacksize and
   pthread_attr_setstack for anything below it.  A size whose guard page
   cannot be added must not silently become a tiny stack.  */

#include <errno.h>
#include <limits.h>
#include <pthread.h>
#include <stdint.h>
#include <unistd.h>

#include <support/check.h>

static char user_stack[PTHREAD_STACK_MIN + 64] __attribute__ ((aligned (16)));

static void *
thread_entry (void *arg)
{
  return arg;
}

static int
do_test (void)
{
  pthread_attr_t attr;
  pthread_t thread;
  size_t size;
  long min = sysconf (_SC_THREAD_STACK_MIN);
  void *ret;
  int token;

  TEST_VERIFY (PTHREAD_STACK_MIN > 0);
  TEST_COMPARE (min, PTHREAD_STACK_MIN);

  TEST_COMPARE (pthread_attr_init (&attr), 0);

  /* Below the minimum is refused.  */
  TEST_COMPARE (pthread_attr_setstacksize (&attr, (size_t) min - 1), EINVAL);
  TEST_COMPARE (pthread_attr_setstacksize (&attr, 0), EINVAL);

  /* The minimum is taken, and a thread runs on it.  */
  TEST_COMPARE (pthread_attr_setstacksize (&attr, (size_t) min), 0);
  TEST_COMPARE (pthread_attr_getstacksize (&attr, &size), 0);
  TEST_COMPARE (size, (size_t) min);
  TEST_COMPARE (pthread_create (&thread, &attr, thread_entry, &token), 0);
  TEST_COMPARE (pthread_join (thread, &ret), 0);
  TEST_VERIFY (ret == &token);

  /* pthread_attr_setstack refuses it alike.  */
  TEST_COMPARE (pthread_attr_setstack (&attr, user_stack, (size_t) min - 1),
                EINVAL);
  TEST_COMPARE (pthread_attr_setstack (&attr, user_stack, (size_t) min), 0);

  TEST_COMPARE (pthread_attr_destroy (&attr), 0);

  /* A size which leaves no room for the guard page is refused when the
     thread is made, not turned into a stack of a page.  A fresh attribute:
     the one above still names the stack given to setstack.  */
  TEST_COMPARE (pthread_attr_init (&attr), 0);
  TEST_COMPARE (pthread_attr_setstacksize (&attr, (size_t) -1), 0);
  TEST_COMPARE (pthread_create (&thread, &attr, thread_entry, NULL), EAGAIN);
  TEST_COMPARE (pthread_attr_setstacksize (&attr, PTHREAD_STACK_MIN), 0);
  TEST_COMPARE (pthread_attr_setguardsize (&attr, (size_t) -1), 0);
  TEST_COMPARE (pthread_create (&thread, &attr, thread_entry, NULL), EAGAIN);
  TEST_COMPARE (pthread_attr_destroy (&attr), 0);
  return 0;
}

#include <support/test-driver.c>
