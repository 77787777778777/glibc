/* The address checks of mmap and munmap.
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

/* mmap with MAP_FIXED has to fail with ENOMEM for a range which reaches
   beyond the address space, and munmap with EINVAL for such a range and for
   an empty one.  */

#include <errno.h>
#include <stdint.h>
#include <sys/mman.h>
#include <unistd.h>

#include <support/check.h>
#include <support/xunistd.h>

static int
do_test (void)
{
  long page = sysconf (_SC_PAGESIZE);
  void *p, *q;

  TEST_VERIFY_EXIT (page > 0);

  p = xmmap (NULL, page, PROT_READ | PROT_WRITE,
	     MAP_PRIVATE | MAP_ANONYMOUS, -1);

  /* A fixed range of (size_t) -page bytes cannot fit in any address
     space.  */
  errno = 0;
  q = mmap (p, (size_t) -page, PROT_READ | PROT_WRITE,
	    MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
  TEST_VERIFY (q == MAP_FAILED);
  TEST_COMPARE (errno, ENOMEM);

  /* Nor can a fixed range whose end wraps around zero.  */
  errno = 0;
  q = mmap (p, (size_t) -page - (uintptr_t) p + page, PROT_READ | PROT_WRITE,
	    MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
  TEST_VERIFY (q == MAP_FAILED);
  TEST_COMPARE (errno, ENOMEM);

  /* The mapping is untouched.  */
  *(volatile char *) p = 42;

  /* munmap of the last byte of the address type, of a range whose end
     wraps, and of a length of zero.  */
  errno = 0;
  TEST_COMPARE (munmap ((void *) (uintptr_t) -1, 1), -1);
  TEST_COMPARE (errno, EINVAL);

  errno = 0;
  TEST_COMPARE (munmap (p, (size_t) -page - (uintptr_t) p + 2 * page), -1);
  TEST_COMPARE (errno, EINVAL);

  errno = 0;
  TEST_COMPARE (munmap (p, 0), -1);
  TEST_COMPARE (errno, EINVAL);

  /* The page is still there.  */
  TEST_COMPARE (*(volatile char *) p, 42);

  xmunmap (p, page);
  return 0;
}

#include <support/test-driver.c>
