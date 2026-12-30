/* Resource limits.
   Copyright (C) 1994-2026 Free Software Foundation, Inc.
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

#include <stdint.h>
#include <hurd.h>
#include <lock-intern.h>
#include <hurd/exec-ints.h>
#include <hurd/resource.h>
#include "set-hooks.h"

/* This must be given an initializer, or the a.out linking rules will
   not include the entire file when this symbol is referenced. */
struct rlimit _hurd_rlimits[RLIM_NLIMITS] = { { 0, }, };

/* This must be initialized data for the same reason as above, but this is
   intentionally initialized to a bogus value to emphasize the point that
   mutex_init is still required below just in case of unexec.  */
struct mutex _hurd_rlimit_lock = { SPIN_LOCK_INITIALIZER, };

/* A limit as the exec int array carries it: two 32-bit halves of a 64-bit
   value, with all bits set for RLIM_INFINITY.  */

static uint64_t
rlimit_to_u64 (rlim_t limit)
{
  if (limit == RLIM_INFINITY)
    return UINT64_MAX;
  return (uint64_t) limit;
}

/* The other way round: a value that does not fit rlim_t here, or all bits
   set, is RLIM_INFINITY.  */
static rlim_t
u64_to_rlimit (uint64_t value)
{
  if (value == UINT64_MAX || value >= (uint64_t) RLIM_INFINITY)
    return RLIM_INFINITY;
  return (rlim_t) value;
}

/* Put the limits of this process into INTS, for the exec server to pass
   them on to the new program; INIT_EXEC_INTS ints belong to INTS.  */
void
_hurd_rlimits_to_ints (int *ints)
{
  int i;

  ints[INIT_RLIMITS] = RLIM_NLIMITS;
  /* In a critical section, as getrlimit does: no signal handler of this
     thread may ask for the lock while it is held here.  */
  HURD_CRITICAL_BEGIN;
  __mutex_lock (&_hurd_rlimit_lock);
  for (i = 0; i < RLIM_NLIMITS; ++i)
    {
      uint64_t cur = rlimit_to_u64 (_hurd_rlimits[i].rlim_cur);
      uint64_t max = rlimit_to_u64 (_hurd_rlimits[i].rlim_max);
      int *p = &ints[INIT_RLIMITS + 1 + i * INIT_RLIMIT_INTS];

      p[0] = (int) (cur & 0xffffffffu);
      p[1] = (int) (cur >> 32);
      p[2] = (int) (max & 0xffffffffu);
      p[3] = (int) (max >> 32);
    }
  __mutex_unlock (&_hurd_rlimit_lock);
  HURD_CRITICAL_END;
}

/* Take over the limits a parent passed in the int array of the exec server,
   if there are any.  A program does not believe the array: a count of
   limits which does not fit the array means none, and a soft limit above
   the hard one is cut to it.  */
void
_hurd_rlimits_from_ints (const int *ints, size_t intarraysize)
{
  size_t i, count;

  if (intarraysize <= INIT_RLIMITS)
    return;

  count = (unsigned int) ints[INIT_RLIMITS];
  if (count == 0
      || count > (intarraysize - INIT_RLIMITS - 1) / INIT_RLIMIT_INTS)
    return;
  if (count > RLIM_NLIMITS)
    count = RLIM_NLIMITS;

  __mutex_lock (&_hurd_rlimit_lock);
  for (i = 0; i < count; ++i)
    {
      const int *p = &ints[INIT_RLIMITS + 1 + i * INIT_RLIMIT_INTS];
      uint64_t cur = ((uint64_t) (unsigned int) p[0]
		      | (uint64_t) (unsigned int) p[1] << 32);
      uint64_t max = ((uint64_t) (unsigned int) p[2]
		      | (uint64_t) (unsigned int) p[3] << 32);
      rlim_t soft = u64_to_rlimit (cur);
      rlim_t hard = u64_to_rlimit (max);

      if (soft > hard)
	soft = hard;
#ifdef HAVE_MACH_VM_GET_SIZE_LIMIT
      /* The kernel keeps this one with the task; init_rlimit read it from
	 there.  */
      if (i == RLIMIT_AS)
	continue;
#endif
      _hurd_rlimits[i].rlim_cur = soft;
      _hurd_rlimits[i].rlim_max = hard;
    }
  __mutex_unlock (&_hurd_rlimit_lock);
}

static void attribute_used_retain
init_rlimit (void)
{
  int i;

  __mutex_init (&_hurd_rlimit_lock);

#ifdef HAVE_MACH_VM_GET_SIZE_LIMIT
  vm_size_t current, max;
  if (__vm_get_size_limit (__mach_task_self (), &current, &max) == KERN_SUCCESS)
    {
      _hurd_rlimits[RLIMIT_AS].rlim_cur = current;
      _hurd_rlimits[RLIMIT_AS].rlim_max = max;
    }
#endif

  for (i = 0; i < RLIM_NLIMITS; ++i)
    {
      if (_hurd_rlimits[i].rlim_max == 0)
	_hurd_rlimits[i].rlim_max = RLIM_INFINITY;
      if (_hurd_rlimits[i].rlim_cur == 0)
#define I(lim, val) case RLIMIT_##lim: _hurd_rlimits[i].rlim_cur = (val); break
	switch (i)
	  {
	    I (NOFILE, 1024);	/* Linux 2.2.12 uses this initial value.  */

	  default:
	    _hurd_rlimits[i].rlim_cur = _hurd_rlimits[i].rlim_max;
	    break;
	  }
#undef	I
    }
}
SET_RELHOOK (_hurd_preinit_hook, init_rlimit);

/* A thread which held the lock when this task was made by fork is not here to
   release it.  */
static void attribute_used_retain
fork_child_rlimit (void)
{
  __mutex_init (&_hurd_rlimit_lock);
}
text_set_element (_hurd_fork_child_hook, fork_child_rlimit);
