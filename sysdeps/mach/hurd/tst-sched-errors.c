/* The errors of sched_getscheduler and sched_setscheduler.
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

/* sched_getscheduler has to fail with ESRCH if there is no such process, and
   sched_setscheduler with EINVAL if there is no such policy.  */

#include <errno.h>
#include <sched.h>
#include <sys/wait.h>
#include <unistd.h>

#include <support/check.h>

static int
do_test (void)
{
  struct sched_param param = { 0 };
  pid_t pid;
  int status;

  pid = fork ();
  TEST_VERIFY_EXIT (pid >= 0);
  if (pid == 0)
    _exit (0);
  TEST_COMPARE (waitpid (pid, &status, 0), pid);
  TEST_VERIFY (WIFEXITED (status));

  /* The child is gone and reaped: the pid names no process.  */
  errno = 0;
  TEST_COMPARE (sched_getscheduler (pid), -1);
  TEST_COMPARE (errno, ESRCH);

  /* This process exists.  */
  errno = 0;
  TEST_COMPARE (sched_getscheduler (0), SCHED_OTHER);

  /* An unknown policy is EINVAL through errno.  */
  errno = 0;
  TEST_COMPARE (sched_setscheduler (0, -1, &param), -1);
  TEST_COMPARE (errno, EINVAL);

  errno = 0;
  TEST_COMPARE (sched_setscheduler (0, -27367, &param), -1);
  TEST_COMPARE (errno, EINVAL);

  return 0;
}

#include <support/test-driver.c>
