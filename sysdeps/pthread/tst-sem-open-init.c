/* Check the initial value of named semaphores, and that they are shared
   between processes.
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
#include <fcntl.h>
#include <semaphore.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include <support/check.h>
#include <support/support.h>
#include <support/xtime.h>
#include <support/xunistd.h>

static char *name;

static sem_t *
open_new (unsigned int value)
{
  sem_t *s = sem_open (name, O_CREAT | O_EXCL, 0600, value);
  if (s == SEM_FAILED)
    {
      if (errno == ENOSYS || errno == EACCES)
	FAIL_UNSUPPORTED ("sem_open not supported or not allowed: %m");
      FAIL_EXIT1 ("sem_open with value %u: %m", value);
    }
  return s;
}

static void
close_unlink (sem_t *s)
{
  TEST_COMPARE (sem_close (s), 0);
  TEST_COMPARE (sem_unlink (name), 0);
}

/* A new semaphore holds VALUE tokens, no more and no fewer.  */
static void
check_value (unsigned int value)
{
  printf ("info: initial value %u\n", value);
  sem_t *s = open_new (value);

  int got;
  TEST_COMPARE (sem_getvalue (s, &got), 0);
  TEST_COMPARE (got, value);

  for (unsigned int i = 0; i < value; ++i)
    TEST_COMPARE (sem_trywait (s), 0);
  errno = 0;
  TEST_COMPARE (sem_trywait (s), -1);
  TEST_COMPARE (errno, EAGAIN);

  close_unlink (s);
}

/* A post made by another process wakes a waiter.  The child stays alive
   until the parent has been woken, so that nothing but its post can end the
   wait.  */
static void
check_post_from_child (void)
{
  puts ("info: post from another process");
  sem_t *s = open_new (0);

  /* Make sure that the wait below blocks, whatever the initial value
     was.  */
  while (sem_trywait (s) == 0)
    ;

  pid_t pid = xfork ();
  if (pid == 0)
    {
      /* Give the parent the time to block.  */
      sleep (1);
      if (sem_post (s) != 0)
	_exit (1);
      /* The parent ends this process once it has been woken.  */
      sleep (60);
      _exit (2);
    }

  struct timespec start, now, deadline;
  xclock_gettime (CLOCK_MONOTONIC, &start);
  xclock_gettime (CLOCK_REALTIME, &deadline);
  deadline.tv_sec += 10;
  TEST_COMPARE (sem_timedwait (s, &deadline), 0);
  xclock_gettime (CLOCK_MONOTONIC, &now);
  /* The post comes after a second, long before the deadline.  */
  TEST_VERIFY (now.tv_sec - start.tv_sec < 5);

  TEST_COMPARE (kill (pid, SIGKILL), 0);
  int status;
  xwaitpid (pid, &status, 0);
  TEST_VERIFY (WIFSIGNALED (status) && WTERMSIG (status) == SIGKILL);

  close_unlink (s);
}

static int
do_test (void)
{
  name = xasprintf ("/glibc-tst-sem-open-init-%d", (int) getpid ());

  check_value (0);
  check_value (1);
  check_value (3);
  check_post_from_child ();

  free (name);
  return 0;
}

#include <support/test-driver.c>
