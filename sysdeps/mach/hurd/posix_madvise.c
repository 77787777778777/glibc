/* posix_madvise -- POSIX advice about memory usage.  Hurd version.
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
#include <sys/mman.h>

int
posix_madvise (void *addr, size_t len, int advice)
{
  switch (advice)
    {
    case POSIX_MADV_NORMAL:
    case POSIX_MADV_RANDOM:
    case POSIX_MADV_SEQUENTIAL:
    case POSIX_MADV_WILLNEED:
      /* These are the advices of madvise, and only hints: the range is
	 looked at, for a hole, and nothing is done with it.  */
      break;
    case POSIX_MADV_DONTNEED:
      /* Unlike MADV_DONTNEED, this must not lose the contents.  */
      advice = MADV_NORMAL;
      break;
    default:
      return EINVAL;
    }

  /* The error is the value of posix_madvise, not an errno.  */
  return __madvise (addr, len, advice) == 0 ? 0 : errno;
}
