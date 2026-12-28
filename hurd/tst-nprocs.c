/* get_nprocs counts the processors which the program can run on.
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
#include <mach.h>
#include <stdio.h>
#include <sys/sysinfo.h>
#include <unistd.h>

#include <support/check.h>

/* Take a processor out of the set which programs run in, and put it back.  */
static int
do_test (void)
{
  int before = get_nprocs ();
  printf ("get_nprocs says %d\n", before);

  mach_port_t host_priv;
  if (get_privileged_ports (&host_priv, NULL) != 0)
    FAIL_UNSUPPORTED ("only root can look at the processors");

  processor_set_name_t own;
  TEST_COMPARE (task_get_assignment (mach_task_self (), &own), 0);
  processor_set_t own_control;
  TEST_COMPARE (host_processor_set_priv (host_priv, own, &own_control), 0);

  processor_array_t processors;
  mach_msg_type_number_t count;
  TEST_COMPARE (host_processors (host_priv, &processors, &count), 0);
  processor_t moved = MACH_PORT_NULL;
  int in_own_set = 0;
  for (mach_msg_type_number_t i = 0; i < count; ++i)
    {
      processor_set_name_t set;
      /* Fails for a processor which does not run.  */
      if (processor_get_assignment (processors[i], &set) != 0)
	continue;
      if (set == own)
	{
	  ++in_own_set;
	  /* The first processor cannot be moved.  */
	  if (i > 0)
	    moved = processors[i];
	}
    }
  printf ("%d of %u processors are in the set of this program\n",
	  in_own_set, count);
  TEST_COMPARE (before, in_own_set);
  if (moved == MACH_PORT_NULL || in_own_set < 2)
    FAIL_UNSUPPORTED ("no processor to spare");

  processor_set_t other;
  processor_set_name_t other_name;
  TEST_VERIFY_EXIT (processor_set_create (host_priv, &other, &other_name)
		    == 0);
  TEST_COMPARE (processor_assign (moved, other, TRUE), 0);
  int without = get_nprocs ();
  long int online = sysconf (_SC_NPROCESSORS_ONLN);
  TEST_COMPARE (processor_assign (moved, own_control, TRUE), 0);
  TEST_COMPARE (processor_set_destroy (other), 0);

  printf ("one of them moved away: get_nprocs says %d\n", without);
  TEST_COMPARE (without, in_own_set - 1);
  TEST_COMPARE (online, in_own_set - 1);
  TEST_COMPARE (get_nprocs (), in_own_set);
  return 0;
}

#include <support/test-driver.c>
