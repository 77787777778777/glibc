/* Test O_NOFOLLOW on non-symlink files.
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
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <support/check.h>

static int
do_test (void)
{
  char dir[] = "/tmp/tst-open-nofollow-XXXXXX";
  char fifo[256], file[256], link[256];
  struct stat st;
  int fd;

  TEST_VERIFY_EXIT (mkdtemp (dir) != NULL);
  snprintf (fifo, sizeof fifo, "%s/fifo", dir);
  snprintf (file, sizeof file, "%s/file", dir);
  snprintf (link, sizeof link, "%s/link", dir);

  TEST_COMPARE (mkfifo (fifo, 0600), 0);
  fd = open (fifo, O_RDONLY | O_NONBLOCK | O_NOFOLLOW);
  TEST_VERIFY_EXIT (fd >= 0);
  TEST_COMPARE (fstat (fd, &st), 0);
  TEST_VERIFY (S_ISFIFO (st.st_mode));
  close (fd);

  fd = open (file, O_CREAT | O_WRONLY | O_NOFOLLOW, 0600);
  TEST_VERIFY_EXIT (fd >= 0);
  close (fd);
  TEST_COMPARE (symlink (file, link), 0);

  errno = 0;
  TEST_COMPARE (open (link, O_RDONLY | O_NOFOLLOW), -1);
  TEST_COMPARE (errno, ELOOP);

  fd = open (file, O_RDONLY | O_NOFOLLOW);
  TEST_VERIFY_EXIT (fd >= 0);
  close (fd);

  TEST_COMPARE (unlink (link), 0);
  TEST_COMPARE (unlink (file), 0);
  TEST_COMPARE (unlink (fifo), 0);
  TEST_COMPARE (rmdir (dir), 0);
  return 0;
}

#include <support/test-driver.c>
