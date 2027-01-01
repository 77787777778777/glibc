/* A SIGEV_THREAD timer whose thread cannot be started is refused.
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

#include <errno.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <string.h>
#include <time.h>

#include <support/check.h>

static void
cb (union sigval v)
{
  (void) v;
}

static int
do_test (void)
{
#ifndef __GNU__
  /* On Linux the notification thread is made when the timer expires, so
     timer_create does not fail for its attributes.  */
  return 77;
#else
  pthread_attr_t attr;
  struct sigevent ev;
  timer_t t;

  TEST_COMPARE (pthread_attr_init (&attr), 0);
  /* A stack of three quarters of what size_t can count does not fit into
     the address space: the thread cannot be started.  */
  TEST_COMPARE (pthread_attr_setstacksize (&attr, ~(SIZE_MAX >> 2)), 0);

  memset (&ev, 0, sizeof ev);
  ev.sigev_notify = SIGEV_THREAD;
  ev.sigev_notify_function = cb;
  ev.sigev_notify_attributes = &attr;
  errno = 0;
  TEST_COMPARE (timer_create (CLOCK_MONOTONIC, &ev, &t), -1);
  TEST_COMPARE (errno, EAGAIN);

  TEST_COMPARE (pthread_attr_destroy (&attr), 0);
  return 0;
#endif
}

#include <support/test-driver.c>
