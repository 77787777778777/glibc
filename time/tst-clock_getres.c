/* Test the resolution of the process and thread CPU clocks.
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

#include <stdio.h>
#include <time.h>
#include <support/check.h>

static void
check_clock (clockid_t id, const char *name)
{
  struct timespec value;
  struct timespec res = { 0 };

  printf ("testing %s\n", name);
  TEST_COMPARE (clock_gettime (id, &value), 0);
  TEST_COMPARE (clock_getres (id, &res), 0);
  TEST_VERIFY (res.tv_sec >= 0);
  TEST_VERIFY (res.tv_nsec >= 0 && res.tv_nsec < 1000000000);
  TEST_VERIFY (res.tv_sec > 0 || res.tv_nsec > 0);
  TEST_COMPARE (clock_getres (id, NULL), 0);
}

static int
do_test (void)
{
  check_clock (CLOCK_PROCESS_CPUTIME_ID, "CLOCK_PROCESS_CPUTIME_ID");
  check_clock (CLOCK_THREAD_CPUTIME_ID, "CLOCK_THREAD_CPUTIME_ID");
  return 0;
}

#include <support/test-driver.c>
