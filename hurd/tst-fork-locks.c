/* Test that a forked child can use what other threads had locked.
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
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/ioctl.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include <array_length.h>
#include <support/check.h>
#include <support/support.h>
#include <support/temp_file.h>
#include <support/tty.h>
#include <support/xthread.h>
#include <support/xtime.h>
#include <support/xunistd.h>

#define THREADS 3
#define FORKS 200
#define SECONDS 8		/* For the forks, at most.  */
#define PATIENCE 5		/* Seconds which a child gets.  */

static int null;

static void
use_open (void)
{
  int fd = open ("/dev/null", O_RDONLY);
  TEST_VERIFY_EXIT (fd >= 0);
  xclose (fd);
}

static void
use_read (void)
{
  char c;
  TEST_VERIFY_EXIT (read (null, &c, 1) == 0);
}

static void
use_ids (void)
{
  TEST_VERIFY_EXIT (getuid () != -1);
}

static void
use_auth (void)
{
  TEST_VERIFY_EXIT (seteuid (geteuid ()) == 0);
}

/* Change the user.  This takes several steps, as each port to a file or a
   server has its own.  */
static void
use_users (void)
{
  TEST_VERIFY_EXIT (seteuid (1) == 0);
  TEST_VERIFY_EXIT (seteuid (0) == 0);
}

/* A new file gets the user of the port to the directory.  This must be the one
   whom the process believes to be.  */
static void
check_user (void)
{
  char name[32];
  struct stat64 st;
  int fd;

  snprintf (name, sizeof name, "%d", (int) getpid ());
  fd = xopen (name, O_WRONLY | O_CREAT | O_EXCL, 0600);
  xfstat64 (fd, &st);
  xunlink (name);
  if (st.st_uid != geteuid ())
    FAIL_EXIT1 ("a new file belongs to %ld, the process is %ld",
		(long int) st.st_uid, (long int) geteuid ());
}

static void
use_limits (void)
{
  struct rlimit limit;
  TEST_VERIFY_EXIT (getrlimit (RLIMIT_NOFILE, &limit) == 0);
}

static void
use_break (void)
{
  TEST_VERIFY_EXIT (sbrk (0) != (void *) -1);
}

static void
use_timer (void)
{
  struct itimerval timer;
  TEST_VERIFY_EXIT (getitimer (ITIMER_REAL, &timer) == 0);
}

static const struct
{
  const char *name;
  void (*use) (void);		/* What the other threads do ...  */
  void (*check) (void);		/* ... and the child, if not the same.  */
  bool tty;			/* With a controlling terminal.  */
  bool root;			/* For root only.  */
} cases[] =
  {
    { "open", use_open },
    { "open with a terminal", use_open, .tty = true },
    { "read", use_read },
    { "getuid", use_ids },
    { "seteuid", use_auth },
    { "another user", use_users, check_user, .root = true },
    { "getrlimit", use_limits },
    { "sbrk", use_break },
    { "getitimer", use_timer },
  };

static void *
use_again (void *use)
{
  while (1)
    ((void (*) (void)) use) ();
  return NULL;
}

/* Return whether child I, the process PID, ends without an error.  */
static bool
ends (int i, pid_t pid)
{
  struct timespec start, now;
  int status;

  xclock_gettime (CLOCK_MONOTONIC, &start);
  do
    {
      pid_t ret = waitpid (pid, &status, WNOHANG);
      /* It fails if another thread gets a new port to the proc server
	 meanwhile.  */
      TEST_VERIFY_EXIT (ret >= 0 || errno == EIEIO);
      if (ret == pid)
	{
	  if (status != 0)
	    printf ("child %d fails\n", i);
	  return status == 0;
	}
      usleep (1000);
      xclock_gettime (CLOCK_MONOTONIC, &now);
    }
  while (now.tv_sec - start.tv_sec <= PATIENCE);

  printf ("child %d hangs\n", i);
  kill (pid, SIGKILL);
  xwaitpid (pid, &status, 0);
  return false;
}

/* Fork again and again while other threads call USE, and call CHECK in the
   children.  Return whether all of them came to their end.  */
static bool
check_use (void (*use) (void), void (*check) (void))
{
  for (int i = 0; i < THREADS; ++i)
    xpthread_create (NULL, use_again, use);

  time_t end = time (NULL) + SECONDS;
  for (int i = 0; i < FORKS && time (NULL) < end; ++i)
    {
      pid_t child = xfork ();
      if (child == 0)
	{
	  check ();
	  _exit (0);
	}
      if (! ends (i, child))
	return false;
    }
  return true;
}

static void
get_terminal (void)
{
  int outer, inner;

  TEST_VERIFY_EXIT (setsid () > 0);
  support_openpty (&outer, &inner, NULL, NULL, NULL);
  TEST_VERIFY_EXIT (ioctl (inner, TIOCSCTTY, 0) == 0);
}

static int
do_test (void)
{
  char *dir = support_create_temp_directory ("tst-fork-locks-");

  xchmod (dir, 01777);
  xchdir (dir);
  free (dir);
  null = xopen ("/dev/null", O_RDONLY, 0);

  for (int i = 0; i < array_length (cases); ++i)
    {
      if (cases[i].root && geteuid () != 0)
	{
	  printf ("%s: not tested, only for root\n", cases[i].name);
	  continue;
	}

      /* A process of its own, as the threads stay.  */
      pid_t pid = xfork ();
      if (pid == 0)
	{
	  if (cases[i].tty)
	    get_terminal ();
	  _exit (! check_use (cases[i].use, cases[i].check ?: cases[i].use));
	}
      int status;
      xwaitpid (pid, &status, 0);
      if (status != 0)
	FAIL ("%s: status %#x", cases[i].name, status);
      else
	printf ("%s: all children end\n", cases[i].name);
    }
  return 0;
}

#define TIMEOUT 120
#include <support/test-driver.c>
