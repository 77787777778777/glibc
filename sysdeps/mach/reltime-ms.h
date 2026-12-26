/* The time left until a deadline, in milliseconds, for Mach timeouts.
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

#ifndef _RELTIME_MS_H
#define _RELTIME_MS_H	1

#include <time.h>

/* The longest wait asked of the kernel at once, in milliseconds.  Not
   INT_MAX: GNU Mach turns milliseconds into ticks in 32 bits, which at 100
   ticks a second wraps from 42949673 ms on.  */
#define MAX_WAIT_AT_ONCE	(60 * 60 * 1000)

/* LEFT in milliseconds, rounded up and at most MAX_WAIT_AT_ONCE, or -1 if
   there is none left.  */
static inline int
reltime_ms (const struct timespec *left)
{
  if (left->tv_sec < 0 || (left->tv_sec == 0 && left->tv_nsec == 0))
    return -1;
  if (left->tv_sec >= MAX_WAIT_AT_ONCE / 1000)
    return MAX_WAIT_AT_ONCE;
  return (int)(left->tv_sec * 1000 + (left->tv_nsec + 999999) / 1000000);
}

/* The time left of a wait of LENGTH which began at FROM on CLK, as
   reltime_ms gives it.  LENGTH is not added to FROM: it may be the longest
   there is.  */
static inline int
reltime_left (const struct timespec *from, const struct timespec *length,
	      clockid_t clk)
{
  struct timespec now, left;
  __clock_gettime (clk, &now);

  left.tv_sec = length->tv_sec - (now.tv_sec - from->tv_sec);
  left.tv_nsec = length->tv_nsec - (now.tv_nsec - from->tv_nsec);

  if (left.tv_nsec < 0)
    {
      --left.tv_sec;
      left.tv_nsec += 1000000000;
    }
  else if (left.tv_nsec >= 1000000000)
    {
      ++left.tv_sec;
      left.tv_nsec -= 1000000000;
    }

  return reltime_ms (&left);
}

/* Convert an absolute timeout in nanoseconds to a relative
   timeout in milliseconds, as reltime_ms does.  */
static inline int __attribute__ ((gnu_inline))
compute_reltime (const struct timespec *abstime, clockid_t clk)
{
  struct timespec ts;
  __clock_gettime (clk, &ts);

  ts.tv_sec = abstime->tv_sec - ts.tv_sec;
  ts.tv_nsec = abstime->tv_nsec - ts.tv_nsec;

  if (ts.tv_nsec < 0)
    {
      --ts.tv_sec;
      ts.tv_nsec += 1000000000;
    }

  return reltime_ms (&ts);
}

#endif /* reltime-ms.h */
