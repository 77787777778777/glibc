/* Lowering the break must not let other memory into the data segment.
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

/* One thread lowers and raises the break by a page, another maps pages
   wherever there is room.  The mapping can get the page which the break has
   just left.  The page then belongs to the mapping, and the break cannot be
   raised until it is unmapped.  No page may ever belong to both.  */

#include <errno.h>
#include <stdio.h>
#include <stdint.h>
#include <sys/mman.h>
#include <unistd.h>
#include <support/check.h>
#include <support/xthread.h>
#include <support/xunistd.h>

enum { ROUNDS = 100000, HOLES = 64, TRIES = 2000 };
enum { OF_BREAK = 1, OF_MAPPING = 2 };

static size_t page;
static volatile int done;
static pthread_barrier_t barrier;

static void *
mapper (void *arg)
{
  /* Fill the holes of one page which the process already has.  */
  for (int i = 0; i < HOLES; i++)
    xmmap (0, page, PROT_NONE, MAP_ANON | MAP_PRIVATE, -1);

  xpthread_barrier_wait (&barrier);
  xpthread_barrier_wait (&barrier);

  while (!done)
    {
      volatile char *p = xmmap (0, page, PROT_READ | PROT_WRITE,
				MAP_ANON | MAP_PRIVATE, -1);
      *p = OF_MAPPING;
      for (int i = 0; i < 100; i++)
	if (*p != OF_MAPPING)
	  FAIL_EXIT1 ("the page %p of a mapping is used by the break", p);
      xmunmap ((void *) p, page);
    }
  return 0;
}

static int
do_test (void)
{
  int refused = 0;

  page = sysconf (_SC_PAGESIZE);
  xpthread_barrier_init (&barrier, NULL, 2);
  pthread_t thread = xpthread_create (NULL, mapper, NULL);
  xpthread_barrier_wait (&barrier);

  /* Nothing below allocates from the heap.  */
  uintptr_t now = (uintptr_t) sbrk (0);
  TEST_VERIFY_EXIT (sbrk (-now & (page - 1)) != (void *) -1);
  volatile char *base = sbrk (page);
  TEST_VERIFY_EXIT (base != (void *) -1);
  xpthread_barrier_wait (&barrier);

  for (int i = 0; i < ROUNDS; i++)
    {
      int tries = 0;

      *base = OF_BREAK;
      TEST_VERIFY_EXIT (sbrk (-(intptr_t) page) != (void *) -1);
      while (sbrk (page) == (void *) -1)
	{
	  TEST_COMPARE (errno, ENOMEM);
	  if (++tries == TRIES)
	    FAIL_EXIT1 ("the break cannot be raised any more, round %d", i);
	  /* The other thread may need the processor to unmap the page.  */
	  if (tries > TRIES / 2)
	    usleep (10000);
	}
      refused += tries > 0;
      TEST_VERIFY_EXIT (sbrk (0) == (void *) (base + page));
      if (*base != 0)
	FAIL_EXIT1 ("a page which the break got back is not zero, round %d", i);
    }

  done = 1;
  xpthread_join (thread);
  printf ("info: the mapping had the page in %d of %d rounds\n",
	  refused, ROUNDS);

  /* Nobody else has the page now.  */
  TEST_VERIFY_EXIT (sbrk (-(intptr_t) page) != (void *) -1);
  TEST_VERIFY (sbrk (page) == (void *) base);
  return 0;
}

#include <support/test-driver.c>
