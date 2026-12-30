/* F_GETLK must tell which process holds a record lock.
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

#include <fcntl.h>
#include <unistd.h>
#include <support/check.h>
#include <support/temp_file.h>
#include <support/xunistd.h>

static char *name;

/* Another process asks with both structures.  A record lock belongs to an
   open file on the Hurd, so that process opens the file itself.  */
static void
ask_for (pid_t holder)
{
  pid_t pid = xfork ();
  int status;

  if (pid == 0)
    {
      struct flock fl = { .l_type = F_WRLCK, .l_whence = SEEK_SET };
      struct flock64 fl64 = { .l_type = F_WRLCK, .l_whence = SEEK_SET };
      int fd = xopen (name, O_RDWR, 0);

      TEST_COMPARE (fcntl (fd, F_GETLK, &fl), 0);
      TEST_COMPARE (fl.l_type, F_WRLCK);
      TEST_COMPARE (fl.l_pid, holder);
      TEST_COMPARE (fcntl (fd, F_GETLK64, &fl64), 0);
      TEST_COMPARE (fl64.l_type, F_WRLCK);
      TEST_COMPARE (fl64.l_pid, holder);
      _exit (0);
    }
  xwaitpid (pid, &status, 0);
  TEST_COMPARE (status, 0);
}

static int
do_test (void)
{
  int fd = create_temp_file ("tst-lock-owner.", &name);
  TEST_VERIFY_EXIT (fd >= 0);

  struct flock fl = { .l_type = F_WRLCK, .l_whence = SEEK_SET, .l_pid = 1 };
  TEST_COMPARE (fcntl (fd, F_SETLK, &fl), 0);
  /* What the caller has in there is not looked at, and stays.  */
  TEST_COMPARE (fl.l_pid, 1);
  ask_for (getpid ());
  fl.l_type = F_UNLCK;
  TEST_COMPARE (fcntl (fd, F_SETLK, &fl), 0);

  struct flock64 fl64 = { .l_type = F_WRLCK, .l_whence = SEEK_SET,
			  .l_pid = 1 };
  TEST_COMPARE (fcntl (fd, F_SETLKW64, &fl64), 0);
  TEST_COMPARE (fl64.l_pid, 1);
  ask_for (getpid ());

  xclose (fd);
  return 0;
}

#include <support/test-driver.c>
