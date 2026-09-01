/* setreuid and setregid set the saved ID.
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

/* If the real ID is set, or the effective ID is set to something other
   than the previous real ID, the saved ID becomes the new effective ID.
   So a process which gives root away with setreuid and setregid cannot
   take it back.  The test has to start as root.  */

#include <errno.h>
#include <grp.h>
#include <unistd.h>

#include <support/check.h>
#include <support/xunistd.h>

static void
expect_uids (uid_t real, uid_t effective, uid_t saved)
{
  uid_t r, e, s;
  TEST_COMPARE (getresuid (&r, &e, &s), 0);
  TEST_COMPARE (r, real);
  TEST_COMPARE (e, effective);
  TEST_COMPARE (s, saved);
}

static void
expect_gids (gid_t real, gid_t effective, gid_t saved)
{
  gid_t r, e, s;
  TEST_COMPARE (getresgid (&r, &e, &s), 0);
  TEST_COMPARE (r, real);
  TEST_COMPARE (e, effective);
  TEST_COMPARE (s, saved);
}

static void
cannot_be_root_again (void)
{
  errno = 0;
  TEST_COMPARE (seteuid (0), -1);
  TEST_COMPARE (errno, EPERM);
}

/* Both IDs set, to the same value.  */
static void
users_given_up (void)
{
  TEST_COMPARE (setreuid (1000, 1000), 0);
  expect_uids (1000, 1000, 1000);
  cannot_be_root_again ();
}

/* Both IDs set, to different values.  */
static void
users_two (void)
{
  TEST_COMPARE (setreuid (1000, 1001), 0);
  expect_uids (1000, 1001, 1001);
  cannot_be_root_again ();
}

/* Only the effective ID set: it is saved when it differs from the real ID,
   and the saved ID stays when it does not.  */
static void
users_effective (void)
{
  TEST_COMPARE (setreuid (-1, 1000), 0);
  expect_uids (0, 1000, 1000);
  TEST_COMPARE (setreuid (-1, 0), 0);
  expect_uids (0, 0, 1000);
}

/* Only the real ID set.  */
static void
users_real (void)
{
  TEST_COMPARE (setreuid (1000, -1), 0);
  expect_uids (1000, 0, 0);
}

/* The same for the groups.  Root's list of groups is replaced first, so
   that group 0 is left only as a real or saved ID.  */
static void
drop_to (gid_t real, gid_t effective)
{
  TEST_COMPARE (setgroups (1, (const gid_t[]) { 2000 }), 0);
  TEST_COMPARE (setregid (real, effective), 0);
  expect_gids (real, effective, effective);
  TEST_COMPARE (setreuid (1000, 1000), 0);
  errno = 0;
  TEST_COMPARE (setegid (0), -1);
  TEST_COMPARE (errno, EPERM);
}

static void
groups_given_up (void)
{
  drop_to (1000, 1000);
}

static void
groups_two (void)
{
  drop_to (1000, 1001);
}

static void
groups_effective (void)
{
  TEST_COMPARE (setregid (-1, 1000), 0);
  expect_gids (0, 1000, 1000);
  TEST_COMPARE (setregid (-1, 0), 0);
  expect_gids (0, 0, 1000);
}

static void
groups_real (void)
{
  TEST_COMPARE (setregid (1000, -1), 0);
  expect_gids (1000, 0, 0);
}

static int
do_test (void)
{
  static void (*const cases[]) (void) =
  {
    users_given_up, users_two, users_effective, users_real,
    groups_given_up, groups_two, groups_effective, groups_real,
  };

  if (getuid () != 0 || geteuid () != 0)
    FAIL_UNSUPPORTED ("needs to start as root");

  for (size_t i = 0; i < sizeof cases / sizeof cases[0]; ++i)
    {
      pid_t pid = xfork ();
      if (pid == 0)
	{
	  cases[i] ();
	  _exit (0);
	}
      int status;
      xwaitpid (pid, &status, 0);
      TEST_COMPARE (status, 0);
    }
  return 0;
}

#include <support/test-driver.c>
