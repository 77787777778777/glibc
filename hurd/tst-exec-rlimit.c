/* Resource limits follow a program that is started again.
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
#include <spawn.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>

#include <support/check.h>
#include <support/xspawn.h>
#include <support/xunistd.h>

extern char **environ;

/* The test program starts itself again in four ways and checks in the new
   program that it has the resource limits of the one that started it.  The
   limits are passed to the new program in the command line, one "SOFT:HARD"
   for each limit.  */

enum how
  {
    by_execve,
    by_posix_spawn,
    by_fexecve
  };

/* Write the limits of this process into BUF: one "SOFT:HARD" for each
   limit, separated by blanks.  */
static void
describe_limits (char *buf, size_t size)
{
  char *p = buf;
  size_t left = size;
  int i;

  for (i = 0; i < RLIM_NLIMITS; ++i)
    {
      struct rlimit rl;
      int n;

      if (getrlimit (i, &rl) != 0)
	FAIL_EXIT1 ("getrlimit (%d): %m", i);
      n = snprintf (p, left, "%s%llu:%llu", i == 0 ? "" : " ",
		    (unsigned long long) rl.rlim_cur,
		    (unsigned long long) rl.rlim_max);
      if (n < 0 || (size_t) n >= left)
	FAIL_EXIT1 ("the limits do not fit into the argument");
      p += n;
      left -= n;
    }
}

/* With a limit of 300 open files, the descriptor numbered 300 cannot be
   made and 299 can.  */
static void
check_limit_of_descriptors (void)
{
  errno = 0;
  if (dup2 (0, 300) != -1 || errno != EBADF)
    FAIL_EXIT1 ("dup2 (0, 300) with a limit of 300 open files: %m");

  if (dup2 (0, 299) != 299)
    FAIL_EXIT1 ("dup2 (0, 299) with a limit of 300 open files: %m");

  printf ("descriptors below 300 work, 300 is EBADF\n");
}

/* Check that this process has the limits described in EXPECT, and report
   them as LABEL says.  */
static void
check_limits (const char *expect, const char *label)
{
  const char *p = expect;
  struct rlimit nofile;
  bool failed = false;
  int i;

  for (i = 0; i < RLIM_NLIMITS; ++i)
    {
      struct rlimit rl;
      char *end;
      unsigned long long soft, hard;

      soft = strtoull (p, &end, 10);
      if (end == p || *end != ':')
	FAIL_EXIT1 ("the expected limits are malformed: %s", expect);
      p = end + 1;
      hard = strtoull (p, &end, 10);
      if (end == p || (*end != ' ' && *end != '\0'))
	FAIL_EXIT1 ("the expected limits are malformed: %s", expect);
      p = end + 1;

      if (getrlimit (i, &rl) != 0)
	FAIL_EXIT1 ("getrlimit (%d): %m", i);
      if ((unsigned long long) rl.rlim_cur != soft
	  || (unsigned long long) rl.rlim_max != hard)
	{
	  printf ("%s: limit %d is %llu %llu, the parent had %llu %llu\n",
		  label, i, (unsigned long long) rl.rlim_cur,
		  (unsigned long long) rl.rlim_max, soft, hard);
	  failed = true;
	}
    }

  if (failed)
    FAIL_EXIT1 ("%s: the limits did not arrive", label);

  printf ("%s: all %d limits arrived\n", label, RLIM_NLIMITS);

  if (getrlimit (RLIMIT_NOFILE, &nofile) != 0)
    FAIL_EXIT1 ("getrlimit (RLIMIT_NOFILE): %m");
  if (nofile.rlim_cur == 300)
    check_limit_of_descriptors ();
}

/* Print one limit the way ulimit does.  */
static void
print_limit (rlim_t value)
{
  if (value == RLIM_INFINITY)
    printf ("unlimited");
  else
    printf ("%llu", (unsigned long long) value);
}

/* Set one limit.  */
static void
set_limit (int resource, rlim_t soft, rlim_t hard)
{
  struct rlimit rl = { soft, hard };

  if (setrlimit (resource, &rl) != 0)
    FAIL_EXIT1 ("setrlimit (%d): %m", resource);
}

/* Start this program again as ARGV says, and check that it ends well.  */
static void
run (enum how how, char *const argv[])
{
  pid_t pid;
  int status;

  fflush (stdout);

  switch (how)
    {
    case by_execve:
      pid = xfork ();
      if (pid == 0)
	{
	  execve (argv[0], argv, environ);
	  fprintf (stderr, "execve: %m\n");
	  _exit (1);
	}
      break;

    case by_fexecve:
      pid = xfork ();
      if (pid == 0)
	{
	  int fd = xopen (argv[0], O_RDONLY, 0);

	  fexecve (fd, argv, environ);
	  fprintf (stderr, "fexecve: %m\n");
	  _exit (1);
	}
      break;

    case by_posix_spawn:
      pid = xposix_spawn (argv[0], NULL, NULL, argv, environ);
      break;

    default:
      FAIL_EXIT1 ("no way to start the program: %d", (int) how);
    }

  xwaitpid (pid, &status, 0);
  if (!WIFEXITED (status) || WEXITSTATUS (status) != 0)
    FAIL_EXIT1 ("%s: the program ended with status %#x", argv[3], status);
}

int
main (int argc, char **argv)
{
  /* The limits as the parent has them, and the arguments for the program
     it starts.  */
  char expected[512];
  char *child[] = { argv[0], (char *) "child", expected, (char *) "", NULL };
  char *middle[] = { argv[0], (char *) "middle", expected, (char *) "", NULL };
  struct rlimit rl;
  rlim_t big;

  if (argc > 1 && strcmp (argv[1], "child") == 0)
    {
      if (argc != 4)
	FAIL_EXIT1 ("the child wants its limits in the command line");
      check_limits (argv[2], argv[3]);
      return 0;
    }

  if (argc > 1 && strcmp (argv[1], "print") == 0)
    {
      /* Only say what this program sees: a shell can start the test so to
	 see what the program it starts has got.  */
      if (getrlimit (RLIMIT_NOFILE, &rl) != 0)
	FAIL_EXIT1 ("getrlimit (RLIMIT_NOFILE): %m");
      printf ("open files: ");
      print_limit (rl.rlim_cur);
      printf (" ");
      print_limit (rl.rlim_max);
      printf ("\n");
      return 0;
    }

  if (argc > 1 && strcmp (argv[1], "middle") == 0)
    {
      /* Two execs one after the other: start the child once more.  */
      if (argc != 4)
	FAIL_EXIT1 ("the middle one wants the limits in the command line");
      argv[1] = (char *) "child";
      execve (argv[0], argv, environ);
      FAIL_EXIT1 ("execve: %m");
    }

  /* Without setrlimit the program keeps the limits the C library starts
     with: 1024 open files.  */
  if (getrlimit (RLIMIT_NOFILE, &rl) != 0)
    FAIL_EXIT1 ("getrlimit (RLIMIT_NOFILE): %m");
  if (rl.rlim_cur != 1024)
    FAIL_EXIT1 ("the limit of open files starts as %llu, not 1024",
		(unsigned long long) rl.rlim_cur);

  describe_limits (expected, sizeof (expected));
  child[3] = (char *) "execve, no setrlimit";
  run (by_execve, child);

  /* A limit of open files, no core files, and a largest file well above
     4 GiB (where a 32-bit value would end).  */
  big = sizeof (rlim_t) > 4 ? (rlim_t) (5ULL << 30) : (rlim_t) 3000000000ULL;
  set_limit (RLIMIT_NOFILE, 300, 400);
  set_limit (RLIMIT_CORE, 0, 0);
  set_limit (RLIMIT_FSIZE, big, RLIM_INFINITY);

  describe_limits (expected, sizeof (expected));

  child[3] = (char *) "execve";
  run (by_execve, child);
  child[3] = (char *) "posix_spawn";
  run (by_posix_spawn, child);
  child[3] = (char *) "fexecve";
  run (by_fexecve, child);
  middle[3] = (char *) "two execs";
  run (by_execve, middle);

  return 0;
}
