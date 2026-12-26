/* An alarm which is cancelled in time does not come.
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

#include <time.h>
#include <unistd.h>

#include <support/check.h>

static int
do_test (void)
{
  time_t end = time (NULL) + 5;
  unsigned int round = 0;
  volatile unsigned int spin;

  /* The default action for SIGALRM ends the test.  Wait for a varying short
     while in between: whatever waits for the end of the alarm may be at any
     point of its start when the alarm is cancelled.  */
  do
    {
      TEST_COMPARE (alarm (100), 0);
      for (spin = round % 64 * 1024; spin > 0; spin--);
      TEST_VERIFY (alarm (0) > 90);
      round++;
    }
  while (time (NULL) < end);

  return 0;
}

#include <support/test-driver.c>
