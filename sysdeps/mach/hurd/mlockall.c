/* mlockall -- lock in core all the pages in this process.  Hurd version.
   Copyright (C) 2001-2026 Free Software Foundation, Inc.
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
#include <atomic.h>
#include <hurd.h>
#include <mach/mach_host.h>
#include <memory-locked.h>

/* Cause all currently mapped pages of the process to be memory resident
   until unlocked by a call to the `munlockall', until the process exits,
   or until the process calls `execve'.  */

int
mlockall (int flags)
{
  mach_port_t host;
  error_t err;

  /* For vm_wire_all, zero means to unlock all the memory.  */
  if (flags == 0 || (flags & ~(MCL_CURRENT | MCL_FUTURE)) != 0)
    return __hurd_fail (EINVAL);

  err = __get_privileged_ports (&host, NULL);
  if (err)
    return __hurd_fail (err);

  atomic_store_relaxed (&__hurd_memory_locked, true);
  err = __vm_wire_all (host, __mach_task_self (), flags);
  __mach_port_deallocate (__mach_task_self (), host);
  return err ? __hurd_fail (err) : 0;
}
