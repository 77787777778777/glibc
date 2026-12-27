/* Test that mach_msg_destroy leaves a right alone which the message only
   names, and which it cannot make a right from.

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

#include <stdio.h>

#include <array_length.h>
#include <mach.h>

#include <support/check.h>

/* Destroy a message to NAME, which would have made a right of TYPE from the
   receive right of that name.  */
static void
destroy (mach_port_t name, mach_msg_type_name_t type)
{
  mach_msg_header_t msg =
    {
      .msgh_bits = MACH_MSGH_BITS (type, 0),
      .msgh_size = sizeof msg,
      .msgh_remote_port = name,
    };

  mach_msg_destroy (&msg);
}

static mach_port_urefs_t
refs (mach_port_t name, mach_port_right_t right)
{
  mach_port_urefs_t n;

  if (mach_port_get_refs (mach_task_self (), name, right, &n) != KERN_SUCCESS)
    return 0;
  return n;
}

/* Receive what is queued at PORT, and return how many messages that were.  */
static int
receive_all (mach_port_t port)
{
  struct { mach_msg_header_t head; char body[128]; } msg;
  int n = 0;

  while (mach_msg (&msg.head, MACH_RCV_MSG | MACH_RCV_TIMEOUT, 0,
                   sizeof msg, port, 0, MACH_PORT_NULL) == MACH_MSG_SUCCESS)
    n++;
  return n;
}

static int
do_test (void)
{
  static const struct { mach_msg_type_name_t type; const char *name; } types[]
    = { { MACH_MSG_TYPE_MAKE_SEND, "MAKE_SEND" },
        { MACH_MSG_TYPE_MAKE_SEND_ONCE, "MAKE_SEND_ONCE" } };
  mach_port_t port, once, host = mach_host_self ();
  mach_msg_type_name_t got;
  struct mach_port_status status;

  TEST_VERIFY_EXIT (MACH_PORT_VALID (host));
  TEST_COMPARE (mach_port_allocate (mach_task_self (),
                                    MACH_PORT_RIGHT_RECEIVE, &port),
                KERN_SUCCESS);

  for (int i = 0; i < array_length (types); i++)
    {
      printf ("%s\n", types[i].name);

      /* The receive right is there: a right is made and goes again.  The
         kernel tells PORT when that is a send-once right.  */
      destroy (port, types[i].type);
      TEST_COMPARE (receive_all (port),
                    types[i].type == MACH_MSG_TYPE_MAKE_SEND_ONCE);
      TEST_COMPARE (refs (port, MACH_PORT_RIGHT_RECEIVE), 1);
      TEST_COMPARE (refs (port, MACH_PORT_RIGHT_SEND), 0);
      TEST_COMPARE (mach_port_get_receive_status (mach_task_self (), port,
                                                  &status), KERN_SUCCESS);
      TEST_COMPARE (status.mps_srights, 0);
      TEST_COMPARE (status.mps_sorights, 0);

      /* The receive right was destroyed, and its name is now that of another
         right.  */
      TEST_COMPARE (mach_port_extract_right (mach_task_self (), port,
                                             MACH_MSG_TYPE_MAKE_SEND_ONCE,
                                             &once, &got), KERN_SUCCESS);
      destroy (once, types[i].type);
      TEST_COMPARE (refs (once, MACH_PORT_RIGHT_SEND_ONCE), 1);
      if (refs (once, MACH_PORT_RIGHT_SEND_ONCE) == 1)
        TEST_COMPARE (mach_port_deallocate (mach_task_self (), once),
                      KERN_SUCCESS);
      TEST_COMPARE (receive_all (port), 1);

      mach_port_urefs_t before = refs (host, MACH_PORT_RIGHT_SEND);
      destroy (host, types[i].type);
      TEST_COMPARE (refs (host, MACH_PORT_RIGHT_SEND), before);
    }
  return 0;
}

#include <support/test-driver.c>
