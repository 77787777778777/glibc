/* Test mapping memory over memory with MAP_FIXED on Hurd.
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
#include <limits.h>
#include <mach.h>
#include <mach/vm_statistics.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/param.h>
#include <sys/wait.h>
#include <unistd.h>
#include <support/check.h>
#include <support/temp_file.h>
#include <support/xthread.h>
#include <support/xunistd.h>

#define PAGES 16
#define ROUNDS 2000
#define RW (PROT_READ | PROT_WRITE)
#define ANON (MAP_PRIVATE | MAP_ANONYMOUS)

static size_t page_size;

static vm_prot_t
region_prot (void *p)
{
  vm_address_t address = (vm_address_t) p;
  vm_size_t size;
  vm_prot_t prot, max_prot;
  vm_inherit_t inherit;
  boolean_t shared;
  mach_port_t object;
  vm_offset_t offset;

  TEST_COMPARE (vm_region (mach_task_self (), &address, &size, &prot,
			   &max_prot, &inherit, &shared, &object, &offset),
		KERN_SUCCESS);
  TEST_COMPARE (address <= (vm_address_t) p, 1);
  if (MACH_PORT_VALID (object))
    mach_port_deallocate (mach_task_self (), object);
  return prot;
}

/* The number of bytes in the SIZE bytes at P which are not VALUE.  */
static size_t
others (const unsigned char *p, size_t size, unsigned char value)
{
  size_t n = 0;
  for (size_t i = 0; i < size; i++)
    n += p[i] != value;
  return n;
}

static void
over (void *p, size_t size, int prot, int flags, int fd)
{
  void *q = mmap (p, size, prot, flags | MAP_FIXED, fd, 0);
  if (q != p)
    FAIL_EXIT1 ("mmap (%p, %zu, %#x, %#x) = %p: %m", p, size, prot,
		flags | MAP_FIXED, q);
}

/* New memory in the middle of old: with every protection before and after.  */
static void
test_protections (void)
{
  static const int prots[] = { PROT_NONE, PROT_READ, RW };
  static const vm_prot_t vm_prots[]
    = { VM_PROT_NONE, VM_PROT_READ, VM_PROT_READ | VM_PROT_WRITE };

  for (int before = 0; before < 3; before++)
    for (int after = 0; after < 3; after++)
      {
	unsigned char *p = xmmap (NULL, 4 * page_size, RW, ANON, -1);
	memset (p, 0xaa, 4 * page_size);
	/* The two pages in the middle are not alike.  */
	xmprotect (p + page_size, page_size, prots[before]);

	over (p + page_size, 2 * page_size - 1, prots[after], ANON, -1);
	TEST_COMPARE (region_prot (p + page_size), vm_prots[after]);
	TEST_COMPARE (region_prot (p + 2 * page_size), vm_prots[after]);
	TEST_COMPARE (region_prot (p), VM_PROT_READ | VM_PROT_WRITE);
	TEST_COMPARE (region_prot (p + 3 * page_size),
		      VM_PROT_READ | VM_PROT_WRITE);

	xmprotect (p + page_size, 2 * page_size, RW);
	TEST_COMPARE (others (p, page_size, 0xaa), 0);
	TEST_COMPARE (others (p + page_size, 2 * page_size, 0), 0);
	TEST_COMPARE (others (p + 3 * page_size, page_size, 0xaa), 0);
	memset (p, 0x55, 4 * page_size);
	TEST_COMPARE (others (p, 4 * page_size, 0x55), 0);
	xmunmap (p, 4 * page_size);
      }
}

/* A range with a hole, files, shared memory, and MAP_FIXED_NOREPLACE.  */
static void
test_kinds (void)
{
  unsigned char *p = xmmap (NULL, 4 * page_size, RW, ANON, -1);
  memset (p, 0xaa, 4 * page_size);
  xmunmap (p + page_size, page_size);
  over (p, 4 * page_size, RW, ANON, -1);
  TEST_COMPARE (others (p, 4 * page_size, 0), 0);

  char *name;
  int fd = create_temp_file ("tst-mmap-fixed", &name);
  TEST_VERIFY_EXIT (fd >= 0);
  unsigned char buf[page_size];
  memset (buf, 0x77, page_size);
  xwrite (fd, buf, page_size);

  /* A file over memory, and memory over a file, which must not change.  */
  over (p + page_size, page_size, RW, MAP_PRIVATE, fd);
  TEST_COMPARE (others (p + page_size, page_size, 0x77), 0);
  over (p + page_size, page_size, RW, ANON, -1);
  TEST_COMPARE (others (p + page_size, page_size, 0), 0);
  over (p + page_size, page_size, RW, MAP_SHARED, fd);
  over (p, 4 * page_size, RW, ANON, -1);
  memset (p, 0x11, 4 * page_size);
  over (p + page_size, page_size, PROT_READ, MAP_PRIVATE, fd);
  TEST_COMPARE (others (p + page_size, page_size, 0x77), 0);
  xclose (fd);

  TEST_VERIFY (mmap (p, page_size, RW, ANON | MAP_FIXED_NOREPLACE, -1, 0)
	       == MAP_FAILED);
  TEST_COMPARE (errno, EEXIST);
  TEST_COMPARE (others (p, page_size, 0x11), 0);

  /* What others share stays theirs.  */
  unsigned char *q = xmmap (NULL, page_size, RW, MAP_SHARED | MAP_ANONYMOUS,
			    -1);
  memset (q, 0x22, page_size);
  int gate[2];
  xpipe (gate);
  pid_t pid = xfork ();
  if (pid == 0)
    {
      char c;
      xread (gate[0], &c, 1);
      _exit (others (q, page_size, 0x22) != 0);
    }
  over (q, page_size, RW, ANON, -1);
  memset (q, 0x33, page_size);
  xwrite (gate[1], "", 1);
  int status;
  xwaitpid (pid, &status, 0);
  TEST_COMPARE (status, 0);

  /* A child gets a copy of the new memory.  */
  pid = xfork ();
  if (pid == 0)
    {
      size_t wrong = others (q, page_size, 0x33);
      memset (q, 0x44, page_size);
      _exit (wrong != 0);
    }
  xwaitpid (pid, &status, 0);
  TEST_COMPARE (status, 0);
  TEST_COMPARE (others (q, page_size, 0x33), 0);

  xclose (gate[0]);
  xclose (gate[1]);
  xmunmap (q, page_size);
  xmunmap (p, 4 * page_size);
}

static long int
free_pages (void)
{
  vm_statistics_data_t st;
  TEST_COMPARE (vm_statistics (mach_task_self (), &st), KERN_SUCCESS);
  return st.free_count;
}

/* The replaced pages are free again.  Other programs run at the same time, so
   this has to be seen once.  */
static void
test_pages_freed (void)
{
  const size_t size = 32 * 1024 * 1024;
  long int most = 0;

  for (int i = 0; i < 5 && most < (long int) (size / page_size) * 3 / 4; i++)
    {
      unsigned char *p = xmmap (NULL, size, RW, ANON, -1);
      memset (p, 0xaa, size);
      long int before = free_pages ();
      over (p, size, PROT_NONE, ANON, -1);
      long int freed = free_pages () - before;
      if (freed > most)
	most = freed;
      xmunmap (p, size);
    }
  TEST_VERIFY (most >= (long int) (size / page_size) * 3 / 4);
}

static atomic_int stop;
static atomic_ulong hits;
static unsigned char *watched;

/* Allocate as much as the range has, because the kernel looks for a hole of
   the right size first.  */
static void *
allocator (void *arg)
{
  const size_t size = PAGES * page_size;

  while (!atomic_load_explicit (&stop, memory_order_relaxed))
    {
      unsigned char *p = mmap (NULL, size, RW, ANON, -1, 0);
      if (p == MAP_FAILED)
	continue;
      if (p < watched + size && p + size > watched)
	atomic_fetch_add_explicit (&hits, 1, memory_order_relaxed);
      munmap (p, size);
    }
  return NULL;
}

/* While other threads allocate memory, none of them gets a piece of the range
   which is mapped over, and mmap does not fail.  */
static void
test_race (void)
{
  const size_t size = PAGES * page_size;
  pthread_t threads[2];
  unsigned long int failed = 0;

  watched = xmmap (NULL, size, RW, ANON, -1);
  for (int i = 0; i < 2; i++)
    threads[i] = xpthread_create (NULL, allocator, NULL);
  for (int i = 0; i < ROUNDS; i++)
    if (mmap (watched, size, i % 2 ? RW : PROT_NONE, ANON | MAP_FIXED, -1, 0)
	!= watched)
      failed++;
  atomic_store (&stop, 1);
  for (int i = 0; i < 2; i++)
    xpthread_join (threads[i]);

  TEST_COMPARE (failed, 0);
  TEST_COMPARE (atomic_load (&hits), 0);
}

static long int
locked_pages (void)
{
  vm_statistics_data_t st;
  TEST_COMPARE (vm_statistics (mach_task_self (), &st), KERN_SUCCESS);
  return st.wire_count;
}

/* A new mapping is not locked because the one in its place was, but it is
   after mlockall with MCL_FUTURE.  The kernel counts the locked pages of the
   whole system, so try a few times.  */
static void
test_locked (void)
{
  const long int pages = 1024;
  size_t size = pages * page_size;
  long int locked = 0, left = LONG_MAX, kept = LONG_MAX, future = 0;

  /* A page with another protection on each side, as the kernel may join a
     mapping with one next to it which is not locked.  */
  unsigned char *area = xmmap (NULL, size + 2 * page_size, PROT_NONE, ANON,
			       -1);
  unsigned char *p = area + page_size;

  for (int i = 0; i < 5; i++)
    {
      /* What an earlier round has left locked must not count as locked
	 before this one.  */
      xmunmap (p, size);
      long int before = locked_pages ();
      over (p, size, RW, ANON, -1);
      TEST_COMPARE (mlock (p, size), 0);
      locked = MAX (locked, locked_pages () - before);
      over (p, size, RW, ANON, -1);
      left = MIN (left, locked_pages () - before);
      /* If the kernel took the memory for locked, it would lock it now.  */
      xmprotect (p, size, PROT_READ);
      xmprotect (p, size, RW);
      kept = MIN (kept, locked_pages () - before);
    }
  TEST_VERIFY (locked > pages / 2);
  TEST_VERIFY (left < pages / 2);
  TEST_VERIFY (kept < pages / 2);

  if (mlockall (MCL_FUTURE) != 0)
    {
      printf ("info: mlockall: %m\n");
      TEST_COMPARE (errno, EPERM);
      return;
    }
  for (int i = 0; i < 5; i++)
    {
      xmunmap (p, size);
      long int before = locked_pages ();
      over (p, size, RW, ANON, -1);
      over (p, size, RW, ANON, -1);
      future = MAX (future, locked_pages () - before);
    }
  TEST_VERIFY (future > pages / 2);
}

static int
do_test (void)
{
  page_size = getpagesize ();
  test_protections ();
  test_kinds ();
  test_pages_freed ();
  test_race ();
  /* This comes last, as mmap is another one in a program which has locked
     memory.  */
  test_locked ();
  return 0;
}

#include <support/test-driver.c>
