/* Delay each wake-up that also writes to the word, for tst-robust-exit.
   Copyright (C) 2027 Free Software Foundation, Inc.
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
#include <mach.h>
#include <mach/gnumach.h>
#include <unistd.h>

/* The kernel writes VAL to the word before it wakes the waiters.  */
#define GSYNC_MUTATE 0x10

kern_return_t
__gsync_wake (mach_port_t task, vm_address_t addr, unsigned val, int flags)
{
  __typeof (__gsync_wake) *wake = dlsym (RTLD_NEXT, "__gsync_wake");

  if (flags & GSYNC_MUTATE)
    usleep (300000);
  return wake (task, addr, val, flags);
}
