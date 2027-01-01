/* Copyright (C) 1994-2026 Free Software Foundation, Inc.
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

#include <sys/types.h>
#include <sys/mman.h>
#include <errno.h>
#include <ldsodefs.h>
#include <libc-pointer-arith.h>
#include <atomic.h>
#include <hurd.h>
#include <hurd/fd.h>
#include <memory-locked.h>

bool __hurd_memory_locked;

/* Put anonymous memory which was never used, with the protection PROT, in the
   place of the LEN bytes at ADDR.  They stay allocated all the time, so no
   other thread can get a piece of them.

   This works only for memory which is itself private and anonymous.  When
   there is anything else in the range, or a hole, return an error.  After an
   error the range has to be mapped in another way.

   vm_copy leaves locked memory locked, but a new mapping must not be, except
   after mlockall with MCL_FUTURE.  So this is not for programs which lock
   memory.  */

static kern_return_t
replace_anonymous (vm_address_t addr, vm_size_t len, vm_prot_t prot)
{
  const vm_address_t end = addr + len;
  vm_address_t next = addr;
  vm_address_t unused = 0;
  kern_return_t err;

  if (atomic_load_relaxed (&__hurd_memory_locked))
    return KERN_NO_SPACE;

  while (next < end)
    {
      vm_address_t region = next;
      vm_size_t size;
      vm_prot_t old_prot, max_prot;
      vm_inherit_t inherit;
      boolean_t shared;
      mach_port_t object;
      vm_offset_t offset;

      err = __vm_region (__mach_task_self (), &region, &size, &old_prot,
			 &max_prot, &inherit, &shared, &object, &offset);
      if (err)
	return err;
      if (MACH_PORT_VALID (object))
	__mach_port_deallocate (__mach_task_self (), object);
      if (region > next || shared || inherit != VM_INHERIT_COPY
	  || max_prot != VM_PROT_ALL || MACH_PORT_VALID (object))
	return KERN_NO_SPACE;
      next = region + size;
    }

  /* Nobody inherits the unused memory: with the same inheritance the kernel
     would join it with the memory in front of it, which can be the range
     itself, and then not see that the replaced pages are free.  */
  err = __vm_map (__mach_task_self (), &unused, len, 0, TRUE, MACH_PORT_NULL,
		  0, FALSE, VM_PROT_READ, VM_PROT_READ, VM_INHERIT_NONE);
  if (err)
    return err;
  err = __vm_protect (__mach_task_self (), addr, len, FALSE,
		      VM_PROT_READ | VM_PROT_WRITE);
  if (! err)
    err = __vm_copy (__mach_task_self (), unused, len, addr);
  if (! err)
    err = __vm_protect (__mach_task_self (), addr, len, FALSE, prot);
  __vm_deallocate (__mach_task_self (), unused, len);
  return err;
}

/* Map addresses starting near ADDR and extending for LEN bytes.  from
   OFFSET into the file FD describes according to PROT and FLAGS.  If ADDR
   is nonzero, it is the desired mapping address.  If the MAP_FIXED bit is
   set in FLAGS, the mapping will be at ADDR exactly (which must be
   page-aligned); otherwise the system chooses a convenient nearby address.
   The return value is the actual mapping address chosen or (void *) -1
   for errors (in which case `errno' is set).  A successful `mmap' call
   deallocates any previous mapping for the affected region.  */

void *
__mmap (void *addr, size_t len, int prot, int flags, int fd, off_t offset)
{
  error_t err;
  vm_prot_t vmprot, max_vmprot;
  memory_object_t memobj;
  vm_address_t mapaddr, mask;
  boolean_t copy, anywhere;

  mapaddr = (vm_address_t) addr;

  /* ADDR and OFFSET must be page-aligned.  */
  if ((mapaddr & (__vm_page_size - 1)) || (offset & (__vm_page_size - 1)))
    return (void *) (long int) __hurd_fail (EINVAL);

  if ((flags & MAP_EXCL) && ! (flags & MAP_FIXED))
    return (void *) (long int) __hurd_fail (EINVAL);

  vmprot = VM_PROT_NONE;
  if (prot & PROT_READ)
    vmprot |= VM_PROT_READ;
  if (prot & PROT_WRITE)
    /* No page can be written but not read on x86, and the kernel does
       not map it at all if it is asked for one.  */
    vmprot |= VM_PROT_READ | VM_PROT_WRITE;
  if (prot & PROT_EXEC)
    vmprot |= VM_PROT_EXECUTE;

  copy = ! (flags & MAP_SHARED);
  anywhere = ! (flags & MAP_FIXED);

#ifdef __x86_64__
  if ((addr == NULL) && (prot & PROT_EXEC)
      && HAS_ARCH_FEATURE (Prefer_MAP_32BIT_EXEC))
    flags |= MAP_32BIT;
#endif
  mask = (flags & MAP_32BIT) ? ~(vm_address_t) 0x7FFFFFFF : 0;

  switch (flags & MAP_TYPE)
    {
    default:
      return (void *) (long int) __hurd_fail (EINVAL);

    case MAP_ANON:
      memobj = MACH_PORT_NULL;
      max_vmprot = VM_PROT_ALL;
      break;

    case MAP_FILE:
    case 0:			/* Allow, e.g., just MAP_SHARED.  */
      {
	mach_port_t robj, wobj;
	if (err = HURD_DPORT_USE (fd, __io_map (port, &robj, &wobj)))
	  {
	    if (err == MIG_BAD_ID || err == EOPNOTSUPP || err == ENOSYS)
	      err = ENODEV;	/* File descriptor doesn't support mmap.  */
	    return (void *) (long int) __hurd_dfail (fd, err);
	  }

	/* The descriptor has to be open for reading, whatever PROT is.  */
	if (robj == MACH_PORT_NULL)
	  {
	    if (MACH_PORT_VALID (wobj))
	      __mach_port_deallocate (__mach_task_self (), wobj);
	    return (void *) (long int) __hurd_fail (EACCES);
	  }

	int fprot = prot & (PROT_READ|PROT_WRITE);
	if (prot & PROT_WRITE)
	  fprot |= PROT_READ;
	switch (fprot)
	  {
	  /* Although it apparently doesn't make sense to map a file with
	     protection set to PROT_NONE, it is actually sometimes done.
	     In particular, that's how localedef reserves some space for
	     the locale archive file, the rationale being that some
	     implementations take into account whether the mapping is
	     anonymous or not when selecting addresses.  */
	  case PROT_NONE:
	  case PROT_READ:
            max_vmprot = VM_PROT_READ|VM_PROT_EXECUTE;
            if (wobj == robj)
              max_vmprot |= VM_PROT_WRITE;
	    memobj = robj;
	    if (MACH_PORT_VALID (wobj))
	      __mach_port_deallocate (__mach_task_self (), wobj);
	    break;
	  case PROT_READ|PROT_WRITE:
            max_vmprot = VM_PROT_ALL;
	    if (robj == wobj)
	      {
		memobj = wobj;
		/* Remove extra reference.  */
		__mach_port_deallocate (__mach_task_self (), memobj);
	      }
	    else if (wobj == MACH_PORT_NULL /* Not writable by mapping.  */
		     && copy)
	      /* The file can only be mapped for reading.  Since we are
		 making a private mapping, we will never try to write the
		 object anyway, so we don't care.  */
	      memobj = robj;
	    else
	      {
		if (MACH_PORT_VALID (wobj))
		  __mach_port_deallocate (__mach_task_self (), wobj);
		return (void *) (long int) __hurd_fail (EACCES);
	      }
	    break;
	  default:
	    __builtin_unreachable ();
	  }
	break;
	/* XXX handle MAP_NOEXTEND */
      }
    }

  /* XXX handle MAP_INHERIT */

  if (copy)
    max_vmprot = VM_PROT_ALL;

  /* When ANYWHERE is true but the caller has provided a preferred address,
     try mapping at that address with anywhere = 0 first.  If this fails,
     we'll retry with anywhere = 1 below.  */
  err = __vm_map (__mach_task_self (),
		  &mapaddr, (vm_size_t) len, mask,
		  anywhere && (mapaddr == 0),
		  memobj, (vm_offset_t) offset,
		  copy, vmprot, max_vmprot,
		  copy ? VM_INHERIT_COPY : VM_INHERIT_SHARE);

  if (flags & MAP_FIXED)
    {
      if (err == KERN_NO_SPACE)
	{
	  if (flags & MAP_EXCL)
	    err = EEXIST;
	  else if (memobj != MACH_PORT_NULL || ! copy
		   || (err = replace_anonymous (mapaddr,
						ALIGN_UP (len, __vm_page_size),
						vmprot)))
	    {
	      /* The region is already allocated; deallocate it first.  */
	      /* XXX this is not atomic as it is in unix! */
	      err = __vm_deallocate (__mach_task_self (), mapaddr, len);
	      if (! err)
		err = __vm_map (__mach_task_self (),
				&mapaddr, (vm_size_t) len, mask,
				0, memobj, (vm_offset_t) offset,
				copy, vmprot, max_vmprot,
				copy ? VM_INHERIT_COPY : VM_INHERIT_SHARE);
	    }
	}
    }
  else
    {
      /* This mmap call is allowed to allocate anywhere,  */
      if (mapaddr != 0 && (err == KERN_NO_SPACE || err == KERN_INVALID_ADDRESS))
        /* ...but above, we tried allocating at the specific address,
           and failed to.  Now try again, with anywhere = 1 this time.  */
	err = __vm_map (__mach_task_self (),
			&mapaddr, (vm_size_t) len, mask,
			1, memobj, (vm_offset_t) offset,
			copy, vmprot, max_vmprot,
			copy ? VM_INHERIT_COPY : VM_INHERIT_SHARE);
    }

  if (MACH_PORT_VALID (memobj))
    __mach_port_deallocate (__mach_task_self (), memobj);

  if (err == KERN_PROTECTION_FAILURE)
    err = EACCES;

  /* The range reaches beyond the address space.  */
  if ((flags & MAP_FIXED) && err == KERN_INVALID_ADDRESS)
    err = ENOMEM;

  if (err)
    return (void *) (long int) __hurd_fail (err);

  return (void *) mapaddr;
}

libc_hidden_def (__mmap)
weak_alias (__mmap, mmap)
