/* Copyright (C) 2020-2026 Free Software Foundation, Inc.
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
#include <sched.h>
#include <sys/types.h>
#include <hurd.h>
#include <hurd/port.h>


/* Retrieve scheduling algorithm for a particular purpose.  */
int
__sched_getscheduler (pid_t pid)
{
  if (pid != 0)
    {
      /* All processes have the same policy, but this one has to exist.  */
      pid_t pgrp;
      error_t err = __USEPORT (PROC, __proc_getpgrp (port, pid, &pgrp));
      if (err)
	return __hurd_fail (err);
    }
  return SCHED_OTHER;
}
libc_hidden_def (__sched_getscheduler)
weak_alias (__sched_getscheduler, sched_getscheduler)
