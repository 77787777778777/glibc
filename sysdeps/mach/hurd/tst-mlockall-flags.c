/* What mlockall accepts in its flags.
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

/* mlockall has to fail with EINVAL for unknown flags, and if there are
   none.  It used to unlock all the memory then.  */

#include <errno.h>
#include <sys/mman.h>

#include <support/check.h>

static int
do_test (void)
{
  errno = 0;
  TEST_COMPARE (mlockall (0), -1);
  TEST_COMPARE (errno, EINVAL);

  errno = 0;
  TEST_COMPARE (mlockall (0x100), -1);
  TEST_COMPARE (errno, EINVAL);

  errno = 0;
  TEST_COMPARE (mlockall (MCL_CURRENT | 0x100), -1);
  TEST_COMPARE (errno, EINVAL);

  /* The valid flags are not refused for their value.  */
  errno = 0;
  if (mlockall (MCL_CURRENT | MCL_FUTURE) != 0)
    TEST_VERIFY (errno == EPERM || errno == ENOMEM || errno == EAGAIN);

  return 0;
}

#include <support/test-driver.c>
