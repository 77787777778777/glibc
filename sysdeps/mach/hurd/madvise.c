/* madvise -- Advise system about usage of memory.  Mach/Hurd version.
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
#include <hurd.h>
#include <libc-pointer-arith.h>
#include <mach.h>
#include <sys/mman.h>
#include <sys/param.h>

/* Replace SIZE bytes at START, of memory which is private and anonymous, by
   memory which was never used: it reads as zeros and takes no pages.  The
   range stays allocated all the time, so no other thread can get a piece of
   it.

   Nobody else inherits the unused memory.  With the same inheritance the
   kernel would join it with the memory in front of it, which can be the range
   itself, and then not see that the replaced pages are free.  */

static kern_return_t
discard (vm_address_t start, vm_size_t size)
{
  vm_address_t unused = 0;
  kern_return_t err = __vm_map (__mach_task_self (), &unused, size, 0, TRUE,
				MACH_PORT_NULL, 0, FALSE, VM_PROT_READ,
				VM_PROT_READ, VM_INHERIT_NONE);

  if (err == KERN_SUCCESS)
    {
      err = __vm_copy (__mach_task_self (), unused, size, start);
      __vm_deallocate (__mach_task_self (), unused, size);
    }
  return err;
}

/* Advise the system about particular usage patterns the program follows
   for the region starting at ADDR and extending LEN bytes.  As with
   munmap, no other thread may replace or protect the same range during
   the call.  */

int
__madvise (void *addr, size_t len, int advice)
{
  vm_address_t start = (vm_address_t) addr;
  vm_address_t end = start + ALIGN_UP (len, __vm_page_size);
  boolean_t hole = FALSE;
  boolean_t discard_pages = FALSE;

  if (start % __vm_page_size != 0 || end < start || (end == start && len > 0))
    return __hurd_fail (EINVAL);

  switch (advice)
    {
    case MADV_NORMAL:
    case MADV_RANDOM:
    case MADV_SEQUENTIAL:
    case MADV_WILLNEED:
      /* These are only hints: the range is looked at, for a hole, and
	 nothing is done with it.  */
      break;
    case MADV_DONTNEED:
      discard_pages = TRUE;
      break;
    default:
      return __hurd_fail (EINVAL);
    }

  while (start < end)
    {
      vm_address_t region = start;
      vm_size_t size;
      vm_prot_t prot, max_prot;
      vm_inherit_t inherit;
      boolean_t shared;
      mach_port_t object;
      vm_offset_t offset;
      kern_return_t err;

      err = __vm_region (__mach_task_self (), &region, &size, &prot, &max_prot,
			 &inherit, &shared, &object, &offset);
      if (err != KERN_SUCCESS)
	{
	  /* There is nothing behind START.  */
	  hole = TRUE;
	  break;
	}
      if (MACH_PORT_VALID (object))
	__mach_port_deallocate (__mach_task_self (), object);
      if (region > start)
	{
	  /* As on Linux, go on with the rest and tell about the hole then.  */
	  hole = TRUE;
	  start = region;
	  continue;
	}

      size = MIN (region + size, end) - start;
      if (discard_pages && !(shared || inherit == VM_INHERIT_SHARE))
	{
	  if (MACH_PORT_VALID (object))
	    /* A private mapping of a file, whose contents would have to be
	       those of the file again.  */
	    return __hurd_fail (ENOSYS);
	  else
	    {
	      boolean_t protected = !(prot & VM_PROT_WRITE);

	      if (protected)
		err = __vm_protect (__mach_task_self (), start, size, FALSE,
				    prot | VM_PROT_READ | VM_PROT_WRITE);
	      if (err == KERN_SUCCESS)
		{
		  err = discard (start, size);
		  if (protected)
		    __vm_protect (__mach_task_self (), start, size, FALSE,
				  prot);
		}
	      if (err != KERN_SUCCESS)
		return __hurd_fail (err == KERN_PROTECTION_FAILURE
				    ? EACCES : err);
	    }
	}
      start += size;
    }

  return hole ? __hurd_fail (ENOMEM) : 0;
}
libc_hidden_def (__madvise)
weak_alias (__madvise, madvise)
