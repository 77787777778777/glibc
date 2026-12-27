/* Test threads in a static program that is linked without -lpthread.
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
#include <stdio.h>
#include <unistd.h>

/* Not with the test driver, which might use functions that such a program
   lacks.  */

static int fds[2];

static void *
start (void *arg)
{
  return arg;
}

/* Nobody writes to the pipe.  */
static void *
start_reading (void *arg)
{
  char c;

  if (read (fds[0], &c, 1) == 1)
    puts ("read something");
  return arg;
}

int
main (void)
{
  pthread_t thread;
  void *result = NULL;

  /* A program that lacks functions is killed before it gets here, or waits
     for ever for the end of the second thread.  */
  alarm (20);

  if (pthread_create (&thread, NULL, start, fds) != 0
      || pthread_join (thread, &result) != 0
      || result != fds)
    {
      puts ("FAIL: a thread does not run");
      return 1;
    }

  if (pipe (fds) != 0
      || pthread_create (&thread, NULL, start_reading, NULL) != 0)
    {
      puts ("FAIL: no pipe or thread");
      return 1;
    }
  usleep (100000);
  if (pthread_cancel (thread) != 0
      || pthread_join (thread, &result) != 0
      || result != PTHREAD_CANCELED)
    {
      puts ("FAIL: a thread that reads is not cancelled");
      return 1;
    }

  puts ("ok");
  return 0;
}
