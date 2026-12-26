/* The size of struct hurd_userlink, which callers of libc allocate.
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

#include <array_length.h>
#include <hurd.h>
#include <hurd/port.h>
#include <mach.h>
#include <support/check.h>

/* A program built against the headers from before 9eb4d5ba8a gives libc six
   words.  */
static int
do_test (void)
{
  mach_port_t name = mach_reply_port ();
  TEST_VERIFY_EXIT (MACH_PORT_VALID (name));
  TEST_COMPARE (mach_port_insert_right (mach_task_self (), name, name,
					MACH_MSG_TYPE_MAKE_SEND), 0);
  static struct hurd_port cell;
  _hurd_port_init (&cell, name);

  void *words[12];
  for (int i = 0; i < array_length (words); ++i)
    words[i] = words;
  struct hurd_userlink *link = (struct hurd_userlink *) words;
  mach_port_t port = _hurd_port_get (&cell, link);
  TEST_COMPARE (port, name);
  for (int i = 6; i < array_length (words); ++i)
    TEST_VERIFY (words[i] == words);
  _hurd_port_free (&cell, link, port);
  return 0;
}

#include <support/test-driver.c>
