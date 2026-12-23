/* Cleanup function for `struct hurd_port' users.
   Copyright (C) 1995-2026 Free Software Foundation, Inc.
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

#include <mach.h>
#include <stddef.h>
#include <stdint.h>
#include <hurd/port.h>

_Static_assert (sizeof (struct hurd_userlink) == 6 * sizeof (void *)
		&& (offsetof (struct hurd_userlink, cleanup)
		    == 4 * sizeof (void *)),
		"struct hurd_userlink is part of the ABI");

/* The last user of the send right CLEANUP_DATA is now doing
   `longjmp (ENV, VAL)', and this will unwind the frame of
   that last user.  Deallocate the right he will never get back to using.  */

void
_hurd_port_cleanup (void *cleanup_data, jmp_buf env, int val)
{
  mach_port_t port = (mach_port_t) (uintptr_t) cleanup_data;
  __mach_port_deallocate (__mach_task_self (), port);
}

void
_hurd_port_link_cleanup (void *cleanup_data, jmp_buf env, int val)
{
  /* See <hurd/port.h>.  */
}

mach_port_t
_hurd_port_locked_clear (struct hurd_port *port)
{
  struct hurd_userlink *head = port->users;

  if (_hurd_userlink_clear (&port->users))
    return port->port;

  /* The head of the detached chain has no predecessor.  Keep the name of the
     port in that place, shifted and with the low bit set: a user who is
     unwound past has no other way to learn what to deallocate.  A name which
     does not fit, possible only where pointers are no wider than port names,
     is left out, and such a user leaks the right.  */
  if (port->port <= UINTPTR_MAX >> 1)
    head->resource.prevp
      = (struct hurd_userlink **) ((uintptr_t) port->port << 1 | 1);
  return MACH_PORT_NULL;
}

int
_hurd_userlink_unwind (struct hurd_userlink *link,
		       void (**cleanup) (void *, jmp_buf, int), void **data)
{
  struct hurd_port *port;
  uintptr_t prevp;
  int dealloc;

  *cleanup = link->cleanup;
  *data = link->cleanup_data;
  if (link->cleanup != &_hurd_port_link_cleanup)
    return _hurd_userlink_unlink (link);

  port = link->cleanup_data;
  __spin_lock (&port->lock);
  prevp = (uintptr_t) link->resource.prevp;
  dealloc = _hurd_userlink_unlink (link);
  __spin_unlock (&port->lock);

  /* The last user of a port which has left the cell is the head of the
     detached chain, so PREVP has its name.  */
  if (!dealloc || (prevp & 1) == 0)
    return 0;

  *cleanup = &_hurd_port_cleanup;
  *data = (void *) (prevp >> 1);
  return 1;
}

/* We were cancelled while using a port, and called from the cleanup unwinding.
 */

void
_hurd_port_use_cleanup (void *arg)
{
  struct _hurd_port_use_data *data = arg;

  _hurd_port_free (data->p, &data->link, data->port);
}
