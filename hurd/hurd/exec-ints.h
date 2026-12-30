/* Ints which follow the standard ones in the array the exec server passes
   to a new program.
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

#ifndef _HURD_EXEC_INTS_H
#define _HURD_EXEC_INTS_H 1

#include <sys/resource.h>

/* The standard ints the exec server passes reach from INIT_UMASK to
   INIT_INT_MAX (hurd/hurd_types.h).  More may follow them.  The int which
   says what follows stands at a fixed index, so that the Hurd can add
   standard ints later: the ints from INIT_INT_MAX up to this one are zero.

   At this index stands how many limits follow: RLIM_NLIMITS, or zero for
   none.  For each limit four ints follow: the low and the high half of
   rlim_cur, then the low and the high half of rlim_max.  A value with all
   bits set stands for RLIM_INFINITY, whatever the width of rlim_t here.  */
#define INIT_RLIMITS 32

/* Number of ints for each limit: the four halves.  */
#define INIT_RLIMIT_INTS 4

/* Number of ints the C library sends to the exec server: the standard ints,
   the one at INIT_RLIMITS and four for each limit.  */
#define INIT_EXEC_INTS (INIT_RLIMITS + 1 + INIT_RLIMIT_INTS * RLIM_NLIMITS)

/* Put the resource limits of this process into INTS, which must have room
   for INIT_EXEC_INTS ints.  */
extern void _hurd_rlimits_to_ints (int *ints) attribute_hidden;

/* Take over the resource limits a parent passed in the int array of the
   exec server, if any.  INTARRAYSIZE ints belong to INTS.  */
extern void _hurd_rlimits_from_ints (const int *ints, size_t intarraysize)
     attribute_hidden;

#endif /* hurd/exec-ints.h */
