/* A mapping protected for writing only, and the mode a descriptor is open
   in.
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

/* Memory which is mapped with PROT_WRITE alone can be written, and on x86
   it can be read as well.  To map a file, the descriptor has to be open for
   reading whatever the protection is, and for a shared mapping which can be
   written, also for writing.  */

#include <errno.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>

#include <support/check.h>
#include <support/temp_file.h>
#include <support/xunistd.h>

static int
do_test (void)
{
  long pgsz = sysconf (_SC_PAGESIZE);
  char *name, *q, *r;
  int fd, rfd, wfd;
  void *p;

  TEST_VERIFY_EXIT (pgsz > 0);
  fd = create_temp_file ("tst-mmap-write-only", &name);
  TEST_VERIFY_EXIT (fd >= 0);
  xftruncate (fd, pgsz);
  rfd = xopen (name, O_RDONLY, 0);
  wfd = xopen (name, O_WRONLY, 0);

  /* Anonymous memory mapped for writing is written and read.  */
  for (int shared = 0; shared < 2; shared++)
    {
      q = xmmap (NULL, pgsz, PROT_WRITE,
		 (shared ? MAP_SHARED : MAP_PRIVATE) | MAP_ANONYMOUS, -1);
      q[0] = 42;
      TEST_COMPARE (q[0], 42);
      xmunmap (q, pgsz);
    }

  /* mprotect to PROT_WRITE alone leaves the page readable.  */
  q = xmmap (NULL, pgsz, PROT_READ | PROT_WRITE,
	     MAP_PRIVATE | MAP_ANONYMOUS, -1);
  q[0] = 7;
  xmprotect (q, pgsz, PROT_WRITE);
  TEST_COMPARE (q[0], 7);
  q[1] = 9;
  TEST_COMPARE (q[1], 9);
  xmunmap (q, pgsz);

  /* Writing through a PROT_WRITE mapping of a file open for writing
     reaches the file.  */
  q = mmap (NULL, pgsz, PROT_WRITE, MAP_SHARED, fd, 0);
  TEST_VERIFY_EXIT (q != MAP_FAILED);
  q[0] = 0x5a;
  r = mmap (NULL, pgsz, PROT_READ, MAP_SHARED, fd, 0);
  TEST_VERIFY_EXIT (r != MAP_FAILED);
  TEST_COMPARE (r[0], 0x5a);
  xmunmap (q, pgsz);
  xmunmap (r, pgsz);

  /* A private PROT_WRITE mapping of a file open only for reading is
     allowed: only a shared mapping for writing needs the write mode.  */
  q = mmap (NULL, pgsz, PROT_WRITE, MAP_PRIVATE, rfd, 0);
  TEST_VERIFY_EXIT (q != MAP_FAILED);
  q[0] = 1;
  TEST_COMPARE (q[0], 1);
  xmunmap (q, pgsz);

  /* mprotect can make a private mapping of a file open only for reading
     writable, but not a shared one.  */
  q = mmap (NULL, pgsz, PROT_READ, MAP_PRIVATE, rfd, 0);
  TEST_VERIFY_EXIT (q != MAP_FAILED);
  xmprotect (q, pgsz, PROT_WRITE);
  q[0] = 3;
  TEST_COMPARE (q[0], 3);
  xmunmap (q, pgsz);

  r = mmap (NULL, pgsz, PROT_READ, MAP_SHARED, rfd, 0);
  TEST_VERIFY_EXIT (r != MAP_FAILED);
  errno = 0;
  TEST_COMPARE (mprotect (r, pgsz, PROT_WRITE), -1);
  TEST_COMPARE (errno, EACCES);
  xmunmap (r, pgsz);

  /* A shared mapping for writing needs the write mode.  */
  errno = 0;
  p = mmap (NULL, pgsz, PROT_WRITE, MAP_SHARED, rfd, 0);
  TEST_VERIFY (p == MAP_FAILED);
  TEST_COMPARE (errno, EACCES);

  /* A descriptor not open for reading fails whatever the protection.  */
  errno = 0;
  p = mmap (NULL, pgsz, PROT_WRITE, MAP_SHARED, wfd, 0);
  TEST_VERIFY (p == MAP_FAILED);
  TEST_COMPARE (errno, EACCES);
  errno = 0;
  p = mmap (NULL, pgsz, PROT_READ, MAP_SHARED, wfd, 0);
  TEST_VERIFY (p == MAP_FAILED);
  TEST_COMPARE (errno, EACCES);
  errno = 0;
  p = mmap (NULL, pgsz, PROT_NONE, MAP_PRIVATE, wfd, 0);
  TEST_VERIFY (p == MAP_FAILED);
  TEST_COMPARE (errno, EACCES);

  xclose (fd);
  xclose (rfd);
  xclose (wfd);
  return 0;
}

#include <support/test-driver.c>
