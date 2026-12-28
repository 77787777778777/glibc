/* Test that mach_msg_destroy releases the memory of a message and no more.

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

#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include <array_length.h>
#include <libc-pointer-arith.h>
#include <mach.h>

#include <support/check.h>

struct message
{
  mach_msg_header_t head;
  char body[128];
};

/* Add the SIZE bytes at DATA to MSG, in which everything is aligned.  */
static void
add (struct message *msg, const void *data, size_t size)
{
  size_t end = msg->head.msgh_size + ALIGN_UP (size, __alignof__ (uintptr_t));

  TEST_VERIFY_EXIT (end <= sizeof *msg);
  memcpy ((char *) msg + msg->head.msgh_size, data, size);
  msg->head.msgh_size = end;
}

/* Add the LENGTH characters at DATA to MSG, themselves if INSIDE, or else as
   memory which is sent along.  */
static void
add_chars (struct message *msg, char *data, size_t length, bool inside)
{
  mach_msg_type_long_t type = { 0 };

  type.msgtl_header.msgt_inline = inside;
  type.msgtl_header.msgt_longform = TRUE;
  type.msgtl_name = MACH_MSG_TYPE_CHAR;
  type.msgtl_size = 8;
  type.msgtl_number = length;
  add (msg, &type, sizeof type);
  if (inside)
    add (msg, data, length);
  else
    add (msg, &data, sizeof data);
}

/* Return whether there is memory at ADDR.  */
static bool
mapped (char *addr)
{
  vm_address_t start = (vm_address_t) addr;
  vm_size_t size;
  vm_prot_t prot, max_prot;
  vm_inherit_t inherit;
  boolean_t shared;
  mach_port_t object = MACH_PORT_NULL;
  vm_offset_t offset;

  if (vm_region (mach_task_self (), &start, &size, &prot, &max_prot,
                 &inherit, &shared, &object, &offset) != KERN_SUCCESS)
    return false;
  if (MACH_PORT_VALID (object))
    mach_port_deallocate (mach_task_self (), object);
  return start <= (vm_address_t) addr;
}

static int
do_test (void)
{
  /* Where the data of a message begins and ends, in three pages.  */
  const size_t page = vm_page_size;
  const struct { size_t start, end; } cases[] =
    {
      { 0, page },
      { 0, page - 1 },
      { 8, page },
      { 1, page },
      { 5, page },
      { page - 1, page },
      { 7, page - 2 },
      { 3, 2 * page },
      { 1, page + 1 },
    };

  for (int i = 0; i < array_length (cases); i++)
    {
      size_t start = cases[i].start, end = cases[i].end;
      vm_address_t area = 0;
      struct message msg =
        {
          .head.msgh_bits = MACH_MSGH_BITS_COMPLEX,
          .head.msgh_size = sizeof msg.head,
        };

      printf ("%zu to %zu\n", start, end);

      TEST_COMPARE (vm_allocate (mach_task_self (), &area, 3 * page, TRUE),
                    KERN_SUCCESS);
      char *mem = (char *) area;
      memset (mem, 'x', 3 * page);

      /* The item before the memory has a length which is not a multiple of
         the alignment: what follows it has to be found all the same.  */
      add_chars (&msg, mem, 3, true);
      add_chars (&msg, mem + start, end - start, false);
      add_chars (&msg, mem, 3, true);
      mach_msg_destroy (&msg.head);

      /* The pages in which there is data of the message are gone, the
         others are not.  */
      for (int p = 0; p < 3; p++)
        TEST_COMPARE (mapped (mem + p * page), p * page >= end);

      vm_deallocate (mach_task_self (), area, 3 * page);
    }
  return 0;
}

#include <support/test-driver.c>
