/* Check peer credentials on local socket pairs.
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
#include <string.h>
#include <support/check.h>
#include <support/xunistd.h>
#include <sys/socket.h>

static void
check_pair (int type)
{
  int pair[2];
  TEST_VERIFY_EXIT (socketpair (AF_LOCAL, type, 0, pair) == 0);
  struct ucred cred;
  socklen_t len = sizeof cred;
  if (getsockopt (pair[0], SOL_SOCKET, SO_PEERCRED, &cred, &len) < 0)
    {
      if (errno == ENOPROTOOPT)
	FAIL_UNSUPPORTED ("The local socket server lacks SO_PEERCRED");
      FAIL_EXIT1 ("getsockopt: %m");
    }
  TEST_COMPARE (len, sizeof cred);
  TEST_COMPARE (cred.uid, geteuid ());
  TEST_COMPARE (cred.gid, getegid ());

  unsigned char buf[sizeof cred];
  memset (buf, 0xa5, sizeof buf);
  len = sizeof buf - 1;
  TEST_VERIFY_EXIT (getsockopt (pair[0], SOL_SOCKET, SO_PEERCRED,
			       buf, &len) == 0);
  TEST_COMPARE (len, sizeof buf - 1);
  TEST_COMPARE_BLOB (buf, sizeof buf - 1, &cred, sizeof buf - 1);
  TEST_COMPARE (buf[sizeof buf - 1], 0xa5);
  xclose (pair[0]);
  xclose (pair[1]);
}

static int
do_test (void)
{
  check_pair (SOCK_STREAM);
  check_pair (SOCK_DGRAM);
  return 0;
}

#include <support/test-driver.c>
