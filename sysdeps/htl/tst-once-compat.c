/* pthread_once is there in version GLIBC_2.41 too, which binaries built
   against Debian's C library of that version ask for.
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

#include <dlfcn.h>
#include <pthread.h>
#include <stddef.h>

#include <support/check.h>

static int runs;

static void
init (void)
{
  ++runs;
}

static int
do_test (void)
{
  int (*once) (pthread_once_t *, void (*) (void))
    = dlvsym (RTLD_DEFAULT, "pthread_once", "GLIBC_2.41");
  TEST_VERIFY_EXIT (once != NULL);

  static pthread_once_t control = PTHREAD_ONCE_INIT;
  TEST_COMPARE (once (&control, init), 0);
  TEST_COMPARE (runs, 1);
  TEST_COMPARE (once (&control, init), 0);
  /* A control used through the old version is done for the new one.  */
  TEST_COMPARE (pthread_once (&control, init), 0);
  TEST_COMPARE (runs, 1);
  return 0;
}

#include <support/test-driver.c>
