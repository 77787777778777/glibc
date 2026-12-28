/* Check the ownership of sockets made after changing identity.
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
#include <support/check.h>
#include <support/xthread.h>
#include <support/xunistd.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

static void
check_socket (uid_t uid, gid_t gid)
{
  int fd = socket (AF_LOCAL, SOCK_STREAM, 0);
  TEST_VERIFY_EXIT (fd >= 0);
  struct stat st;
  TEST_VERIFY_EXIT (fstat (fd, &st) == 0);
  TEST_COMPARE (st.st_uid, uid);
  TEST_COMPARE (st.st_gid, gid);
  TEST_VERIFY_EXIT (close (fd) == 0);
}

/* Look up a server which does not exist.  Its absence is not remembered, so
   the lock of the servers is held most of the time.  */
static void *
look_up (void *arg)
{
  while (1)
    TEST_VERIFY_EXIT (socket (AF_APPLETALK, SOCK_STREAM, 0) == -1);
  return NULL;
}

/* Fork while another thread looks up a server.  The child does not have that
   thread, and can change its user all the same.  */
static void
check_fork (gid_t gid)
{
  xpthread_create (NULL, look_up, NULL);
  for (int i = 0; i < 20; ++i)
    {
      int status;
      pid_t child = xfork ();

      if (child == 0)
	{
	  TEST_VERIFY_EXIT (seteuid (1000) == 0);
	  check_socket (1000, gid);
	  _exit (0);
	}
      xwaitpid (child, &status, 0);
      TEST_COMPARE (status, 0);
    }
}

static int
do_test (void)
{
  if (geteuid () != 0)
    FAIL_UNSUPPORTED ("needs root to change identity");

  gid_t gid = getegid ();
  gid_t other = gid == 1000 ? 1001 : 1000;
  check_socket (0, gid);
  TEST_VERIFY_EXIT (seteuid (1000) == 0);
  check_socket (1000, gid);
  TEST_VERIFY_EXIT (seteuid (0) == 0);
  check_socket (0, gid);
  TEST_VERIFY_EXIT (setegid (other) == 0);
  check_socket (0, other);
  TEST_VERIFY_EXIT (setegid (gid) == 0);
  check_socket (0, gid);

  check_fork (gid);
  return 0;
}

#include <support/test-driver.c>
