/* Test that descriptor numbers are held to a lowered RLIMIT_NOFILE.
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
#include <paths.h>
#include <spawn.h>
#include <stdio.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>

#include <support/check.h>
#include <support/xunistd.h>

enum
{
  high = 64,			/* The limit while the table fills up.  */
  low = 16,			/* The limit afterwards.  */
  kept = 40			/* A descriptor which stays open above it.  */
};

/* The result of a call which is to fail with ERROR.  A descriptor which it
   hands out instead is closed again.  */
static void
check_error (int line, int result, int error)
{
  int err = errno;
  if (result != -1)
    {
      support_record_failure ();
      printf ("error: line %d: descriptor %d instead of an error\n",
	      line, result);
      if (result >= low && result != kept)
	close (result);
    }
  else if (err != error)
    {
      support_record_failure ();
      errno = err;
      printf ("error: line %d: %m, not error %d\n", line, error);
    }
}
#define CHECK_ERROR(call, error) check_error (__LINE__, (call), (error))

static void
set_limit (rlim_t limit)
{
  struct rlimit r;
  TEST_VERIFY_EXIT (getrlimit (RLIMIT_NOFILE, &r) == 0);
  r.rlim_cur = limit;
  TEST_VERIFY_EXIT (setrlimit (RLIMIT_NOFILE, &r) == 0);
}

/* File actions which were added while the limit allowed their descriptor,
   run after it was lowered.  */
static void
check_spawn (const posix_spawn_file_actions_t *actions)
{
  char *argv[] = { (char *) _PATH_BSHELL, (char *) "-c", (char *) ":", NULL };
  pid_t pid;
  int err = posix_spawn (&pid, _PATH_BSHELL, actions, NULL, argv, environ);
  if (err == 0)
    xwaitpid (pid, NULL, 0);
  /* The descriptor number is bad, or no descriptor is left.  */
  TEST_VERIFY (err == EBADF || err == EMFILE);
}

static int
do_test (void)
{
  struct rlimit r;
  TEST_VERIFY_EXIT (getrlimit (RLIMIT_NOFILE, &r) == 0);
  if (r.rlim_max < high)
    FAIL_UNSUPPORTED ("the hard limit is below %d", high);
  set_limit (high);

  /* Make the descriptor table large.  */
  int fd0 = xopen (_PATH_DEVNULL, O_RDONLY, 0);
  TEST_VERIFY_EXIT (fd0 < low);
  int fd;
  while ((fd = open (_PATH_DEVNULL, O_RDONLY)) >= 0)
    TEST_VERIFY_EXIT (fd < high);
  TEST_COMPARE (errno, EMFILE);

  posix_spawn_file_actions_t dup2_actions, open_actions;
  TEST_COMPARE (posix_spawn_file_actions_init (&dup2_actions), 0);
  TEST_COMPARE (posix_spawn_file_actions_adddup2 (&dup2_actions, fd0,
						  low + 4), 0);
  TEST_COMPARE (posix_spawn_file_actions_init (&open_actions), 0);
  TEST_COMPARE (posix_spawn_file_actions_addopen (&open_actions, low + 4,
						  _PATH_DEVNULL, O_RDONLY, 0),
		0);

  /* Close all from LOW up except KEPT, and lower the limit: every number
     below it is taken.  */
  for (fd = low; fd < high; fd++)
    if (fd != kept)
      xclose (fd);
  set_limit (low);
  TEST_COMPARE (getdtablesize (), low);
  TEST_COMPARE (sysconf (_SC_OPEN_MAX), low);

  int pipefd[2];
  CHECK_ERROR (open (_PATH_DEVNULL, O_RDONLY), EMFILE);
  CHECK_ERROR (dup (fd0), EMFILE);
  CHECK_ERROR (pipe (pipefd), EMFILE);
  CHECK_ERROR (fcntl (fd0, F_DUPFD, 0), EMFILE);
  CHECK_ERROR (fcntl (fd0, F_DUPFD_CLOEXEC, 0), EMFILE);
  CHECK_ERROR (fcntl (fd0, F_DUPFD, low), EINVAL);
  CHECK_ERROR (fcntl (fd0, F_DUPFD, low + 4), EINVAL);
  CHECK_ERROR (fcntl (fd0, F_DUPFD, high * 2), EINVAL);
  CHECK_ERROR (dup2 (fd0, low), EBADF);
  CHECK_ERROR (dup2 (fd0, low + 4), EBADF);
  CHECK_ERROR (dup2 (fd0, kept), EBADF);
  CHECK_ERROR (dup3 (fd0, low + 4, O_CLOEXEC), EBADF);

  /* The one which is open above the limit stays usable.  */
  char c;
  TEST_COMPARE (read (kept, &c, 1), 0);
  TEST_COMPARE (dup2 (kept, kept), kept);
  TEST_VERIFY (fcntl (kept, F_GETFD) >= 0);

  /* One number below the limit is free again.  */
  xclose (low - 4);
  TEST_COMPARE (xopen (_PATH_DEVNULL, O_RDONLY, 0), low - 4);
  xclose (low - 4);
  CHECK_ERROR (fcntl (fd0, F_DUPFD, low - 3), EMFILE);
  TEST_COMPARE (fcntl (kept, F_DUPFD, 0), low - 4);
  TEST_COMPARE (dup2 (kept, low - 1), low - 1);

  check_spawn (&dup2_actions);
  check_spawn (&open_actions);

  /* With a limit of zero there is no number at all.  */
  set_limit (0);
  CHECK_ERROR (open (_PATH_DEVNULL, O_RDONLY), EMFILE);
  CHECK_ERROR (dup (fd0), EMFILE);
  CHECK_ERROR (dup2 (kept, fd0), EBADF);

  /* No limit must not come out as a small or a negative one.  */
  set_limit (high);
  TEST_VERIFY_EXIT (getrlimit (RLIMIT_NOFILE, &r) == 0);
  r.rlim_cur = RLIM_INFINITY;
  if (r.rlim_max == RLIM_INFINITY && setrlimit (RLIMIT_NOFILE, &r) == 0)
    {
      TEST_COMPARE (xopen (_PATH_DEVNULL, O_RDONLY, 0), low);
      TEST_COMPARE (fcntl (fd0, F_DUPFD, high * 3), high * 3);
      TEST_COMPARE (dup2 (fd0, high * 4), high * 4);
    }

  posix_spawn_file_actions_destroy (&dup2_actions);
  posix_spawn_file_actions_destroy (&open_actions);
  return 0;
}

#include <support/test-driver.c>
