/* Test madvise and posix_madvise on Hurd.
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
#include <mach.h>
#include <mach/vm_statistics.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include <support/check.h>
#include <support/temp_file.h>
#include <support/xunistd.h>
#include <support/xthread.h>

#define MB (1024UL * 1024UL)

static size_t page_size;

static long
free_pages (void)
{
  vm_statistics_data_t st;
  TEST_COMPARE (vm_statistics (mach_task_self (), &st), KERN_SUCCESS);
  return (long) st.free_count;
}

static unsigned int
pat (uintptr_t page)
{
  return 0x12345678u ^ (unsigned int) (page * 2654435761u);
}

static void
fill_pages (unsigned char *p, size_t size)
{
  for (size_t o = 0; o < size; o += page_size)
    *(unsigned int *) (p + o) = pat ((uintptr_t) (p + o) / page_size);
}

static size_t
bad_pages (const unsigned char *p, size_t size, int want_zero)
{
  size_t bad = 0;
  for (size_t o = 0; o < size; o += page_size)
    {
      unsigned int v = *(const unsigned int *) (p + o);
      if (want_zero ? v != 0 : v != pat ((uintptr_t) (p + o) / page_size))
	bad++;
    }
  return bad;
}

static unsigned char *
alloc_rw (size_t size)
{
  return xmmap (NULL, size, PROT_READ | PROT_WRITE,
		MAP_PRIVATE | MAP_ANONYMOUS, -1);
}

static vm_prot_t
region_prot (void *p)
{
  vm_address_t a = (vm_address_t) p;
  vm_size_t s;
  vm_prot_t prot, max_prot;
  vm_inherit_t inh;
  boolean_t shared;
  mach_port_t obj;
  vm_offset_t off;
  TEST_COMPARE (vm_region (mach_task_self (), &a, &s, &prot, &max_prot,
			   &inh, &shared, &obj, &off), KERN_SUCCESS);
  if (obj != MACH_PORT_NULL)
    mach_port_deallocate (mach_task_self (), obj);
  return prot;
}

static void
check_unprotect_restore (int prot)
{
  const size_t part = 2 * MB;
  unsigned char *p = alloc_rw (part);
  fill_pages (p, part);
  xmprotect (p, part, prot);
  vm_prot_t before = region_prot (p);
  TEST_COMPARE (madvise (p, part, MADV_DONTNEED), 0);
  TEST_COMPARE (region_prot (p), before);
  xmprotect (p, part, PROT_READ | PROT_WRITE);
  TEST_COMPARE (bad_pages (p, part, 1), (size_t) 0);
  xmunmap (p, part);
}

static atomic_int racer_stop;
static atomic_ulong racer_hits;
static uintptr_t watch_lo, watch_hi;

/* Allocates as much as the range has, because the kernel looks for a hole of
   the right size first.  */
static void *
allocator_thread (void *arg)
{
  const size_t size = watch_hi - watch_lo;
  (void) arg;
  while (!atomic_load_explicit (&racer_stop, memory_order_relaxed))
    {
      unsigned char *p = mmap (NULL, size, PROT_READ | PROT_WRITE,
			       MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
      if (p == MAP_FAILED)
	continue;
      uintptr_t lo = (uintptr_t) p;
      if (lo < watch_hi && lo + size > watch_lo)
	{
	  atomic_fetch_add_explicit (&racer_hits, 1, memory_order_relaxed);
	  memset (p, 0x5a, page_size);
	}
      munmap (p, size);
    }
  return NULL;
}

static int
do_test (void)
{
  page_size = (size_t) sysconf (_SC_PAGESIZE);
  const size_t part = 16 * MB;
  unsigned char *one = alloc_rw (4 * page_size);
  fill_pages (one, 4 * page_size);

  /* Arguments: bad addresses, lengths and advices, length zero and hints.  */
  errno = 0;
  TEST_VERIFY (madvise (one + 1, page_size, MADV_DONTNEED) == -1
	       && errno == EINVAL);
  errno = 0;
  TEST_VERIFY (madvise (one, (size_t) -page_size, MADV_DONTNEED) == -1
	       && errno == EINVAL);
  errno = 0;
  TEST_VERIFY (madvise (one, 0, 999999) == -1 && errno == EINVAL);
  TEST_COMPARE (madvise (one, 0, MADV_DONTNEED), 0);
  TEST_COMPARE (madvise (one, 0, MADV_NORMAL), 0);
  TEST_COMPARE (posix_madvise (one, 0, POSIX_MADV_NORMAL), 0);
  int hints[] = { MADV_NORMAL, MADV_RANDOM, MADV_SEQUENTIAL, MADV_WILLNEED };
  for (unsigned int i = 0; i < sizeof hints / sizeof hints[0]; i++)
    TEST_COMPARE (madvise (one, 4 * page_size, hints[i]), 0);
  TEST_COMPARE (bad_pages (one, 4 * page_size, 0), (size_t) 0);

  /* The middle is given back: free pages rise, zero, neighbours kept.  */
  unsigned char *base = alloc_rw (3 * part);
  fill_pages (base, 3 * part);
  long before = free_pages ();
  TEST_COMPARE (madvise (base + part, part, MADV_DONTNEED), 0);
  long freed = free_pages () - before;
  TEST_VERIFY (freed >= (long) (part / page_size) * 3 / 4);
  TEST_COMPARE (bad_pages (base + part, part, 1), (size_t) 0);
  TEST_COMPARE (bad_pages (base, part, 0), (size_t) 0);
  TEST_COMPARE (bad_pages (base + 2 * part, part, 0), (size_t) 0);

  /* A second time after writing the pages again gives them back too.  */
  fill_pages (base + part, part);
  before = free_pages ();
  TEST_COMPARE (madvise (base + part, part, MADV_DONTNEED), 0);
  TEST_VERIFY (free_pages () - before >= (long) (part / page_size) * 3 / 4);

  /* Length part - 1, not a multiple of a page, still frees part.  */
  unsigned char *np = alloc_rw (part + page_size);
  fill_pages (np, part + page_size);
  TEST_COMPARE (madvise (np, part - 1, MADV_DONTNEED), 0);
  TEST_COMPARE (bad_pages (np, part, 1), (size_t) 0);
  TEST_COMPARE (bad_pages (np + part, page_size, 0), (size_t) 0);
  xmunmap (np, part + page_size);

  /* Memory without write access (PROT_NONE, PROT_READ) works and keeps it.  */
  check_unprotect_restore (PROT_NONE);
  check_unprotect_restore (PROT_READ);

  /* Shared memory is left alone and keeps its contents.  */
  unsigned char *sh = xmmap (NULL, part, PROT_READ | PROT_WRITE,
			     MAP_SHARED | MAP_ANONYMOUS, -1);
  fill_pages (sh, part);
  TEST_COMPARE (madvise (sh, part, MADV_DONTNEED), 0);
  TEST_COMPARE (bad_pages (sh, part, 0), (size_t) 0);
  xmunmap (sh, part);

  /* A private mapping of a file returns ENOSYS and keeps its contents.  */
  int fd = create_temp_file ("tst-madvise", NULL);
  TEST_VERIFY (fd >= 0);
  xftruncate (fd, part);
  unsigned char *fp = xmmap (NULL, part, PROT_READ | PROT_WRITE,
			     MAP_PRIVATE, fd);
  TEST_VERIFY (fp != MAP_FAILED);
  fill_pages (fp, part);
  errno = 0;
  TEST_VERIFY (madvise (fp, part, MADV_DONTNEED) == -1 && errno == ENOSYS);
  TEST_COMPARE (bad_pages (fp, part, 0), (size_t) 0);
  xmunmap (fp, part);
  xclose (fd);

  /* A hole: ENOMEM at the end, mapped parts around it are freed.  */
  unsigned char *h = alloc_rw (6 * page_size);
  fill_pages (h, 6 * page_size);
  xmunmap (h + 2 * page_size, 2 * page_size);
  errno = 0;
  TEST_VERIFY (madvise (h, 6 * page_size, MADV_DONTNEED) == -1
	       && errno == ENOMEM);
  TEST_COMPARE (bad_pages (h, 2 * page_size, 1), (size_t) 0);
  TEST_COMPARE (bad_pages (h + 4 * page_size, 2 * page_size, 1), (size_t) 0);
  xmunmap (h, 2 * page_size);
  xmunmap (h + 4 * page_size, 2 * page_size);

  /* A hint too tells of a hole in the middle of the range, and of one
     which ends behind the memory.  Nothing is given back.  */
  unsigned char *hh = alloc_rw (6 * page_size);
  fill_pages (hh, 6 * page_size);
  xmunmap (hh + 2 * page_size, 2 * page_size);
  errno = 0;
  TEST_VERIFY (madvise (hh, 6 * page_size, MADV_NORMAL) == -1
	       && errno == ENOMEM);
  TEST_COMPARE (posix_madvise (hh, 6 * page_size, POSIX_MADV_NORMAL), ENOMEM);
  TEST_COMPARE (bad_pages (hh, 2 * page_size, 0), (size_t) 0);
  TEST_COMPARE (bad_pages (hh + 4 * page_size, 2 * page_size, 0), (size_t) 0);
  xmunmap (hh, 2 * page_size);
  xmunmap (hh + 4 * page_size, 2 * page_size);

  unsigned char *he = alloc_rw (5 * page_size);
  fill_pages (he, 5 * page_size);
  xmunmap (he + 4 * page_size, page_size);
  errno = 0;
  TEST_VERIFY (madvise (he, 5 * page_size, MADV_NORMAL) == -1
	       && errno == ENOMEM);
  TEST_COMPARE (posix_madvise (he, 5 * page_size, POSIX_MADV_NORMAL), ENOMEM);
  TEST_COMPARE (bad_pages (he, 4 * page_size, 0), (size_t) 0);
  xmunmap (he, 4 * page_size);

  /* Other threads allocating all the time never get a piece of the range.  */
  const size_t small = 16 * page_size;
  unsigned char *rt = alloc_rw (small);
  watch_lo = (uintptr_t) rt;
  watch_hi = watch_lo + small;
  pthread_t th[2];
  th[0] = xpthread_create (NULL, allocator_thread, NULL);
  th[1] = xpthread_create (NULL, allocator_thread, NULL);
  for (int i = 0; i < 2000; i++)
    {
      fill_pages (rt, small);
      TEST_COMPARE (madvise (rt, small, MADV_DONTNEED), 0);
    }
  atomic_store (&racer_stop, 1);
  xpthread_join (th[0]);
  xpthread_join (th[1]);
  TEST_COMPARE (atomic_load (&racer_hits), 0UL);
  TEST_COMPARE (bad_pages (rt, small, 1), (size_t) 0);
  xmunmap (rt, small);

  /* posix_madvise returns 0 and never discards data.  */
  unsigned char *pm = alloc_rw (part);
  fill_pages (pm, part);
  int padv[] = { POSIX_MADV_NORMAL, POSIX_MADV_RANDOM, POSIX_MADV_SEQUENTIAL,
		 POSIX_MADV_WILLNEED, POSIX_MADV_DONTNEED };
  for (unsigned int i = 0; i < sizeof padv / sizeof padv[0]; i++)
    TEST_COMPARE (posix_madvise (pm, part, padv[i]), 0);
  TEST_COMPARE (posix_madvise (pm, part, 999999), EINVAL);
  TEST_COMPARE (bad_pages (pm, part, 0), (size_t) 0);
  xmunmap (pm, part);

  xmunmap (one, 4 * page_size);
  xmunmap (base, 3 * part);
  return 0;
}

#include <support/test-driver.c>
