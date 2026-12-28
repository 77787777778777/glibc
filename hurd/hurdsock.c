/* _hurd_socket_server - Find the server for a socket domain.
   Copyright (C) 1991-2026 Free Software Foundation, Inc.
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

#include <hurd.h>
#include <sys/socket.h>
#include <stdlib.h>
#include <string.h>
#include <hurd/paths.h>
#include <stdio.h>
#include <_itoa.h>
#include <lock-intern.h>	/* For `struct mutex'.  */
#include "hurdmalloc.h"		/* XXX */
#include "set-hooks.h"

static struct mutex lock;	/* Held while a server is looked up, too.  */

static file_t *servers;
static int max_domain = -1;

/* Called in the critical section of _hurd_setauth, after the directory
   ports have been reauthenticated.  The lookup below holds LOCK through
   insertion so that an old lookup cannot refill the cache afterwards.  */
static void attribute_used_retain
reauth_socket_servers (auth_t new_auth)
{
  __mutex_lock (&lock);
  for (int i = 0; i <= max_domain; ++i)
    if (servers[i] != MACH_PORT_NULL)
      {
	__mach_port_deallocate (__mach_task_self (), servers[i]);
	servers[i] = MACH_PORT_NULL;
      }
  __mutex_unlock (&lock);
}
text_set_element (_hurd_reauth_hook, reauth_socket_servers);

/* Return a port to the socket server for DOMAIN.
   Socket servers translate nodes in the directory _SERVERS_SOCKET
   (canonically /servers/socket).  These naming point nodes are named
   by the simplest decimal representation of the socket domain number,
   for example "/servers/socket/3".

   Socket servers are assumed not to change very often.
   Cache the ports until the process changes its authentication.  */

socket_t
_hurd_socket_server (int domain, int dead)
{
  socket_t server;

  if (domain < 0)
    return __hurd_fail (EAFNOSUPPORT), MACH_PORT_NULL;

retry:
  HURD_CRITICAL_BEGIN;
  __mutex_lock (&lock);

  if (domain > max_domain)
    {
      error_t save = errno;
      file_t *new = realloc (servers, (domain + 1) * sizeof (file_t));
      if (new != NULL)
	{
	  do
	    new[++max_domain] = MACH_PORT_NULL;
	  while (max_domain < domain);
	  servers = new;
	}
      else
	/* No space to cache the port; we will just fetch it anew below.  */
	errno = save;
    }

  /* Keep a reference for the caller.  Even a signal handler can change
     authentication between leaving the critical section and the RPC.  */
  if (domain <= max_domain && servers[domain] != MACH_PORT_NULL
      && (dead || __mach_port_mod_refs (__mach_task_self (), servers[domain],
					MACH_PORT_RIGHT_SEND, 1)))
    {
      /* The old port is dead or we cannot get another reference.  */
      __mach_port_deallocate (__mach_task_self (), servers[domain]);
      servers[domain] = MACH_PORT_NULL;
    }

  if (domain > max_domain || servers[domain] == MACH_PORT_NULL)
    {
      char name[sizeof (_SERVERS_SOCKET) + 100];
      char *np = &name[sizeof (name)];
      *--np = '\0';
      np = _itoa (domain, np, 10, 0);
      *--np = '/';
      np -= sizeof (_SERVERS_SOCKET) - 1;
      memcpy (np, _SERVERS_SOCKET, sizeof (_SERVERS_SOCKET) - 1);
      server = __file_name_lookup (np, 0, 0);
      /* The lookup gives the caller its right.  Take one for the cache.  */
      if (domain <= max_domain && server != MACH_PORT_NULL
	  && !__mach_port_mod_refs (__mach_task_self (), server,
				    MACH_PORT_RIGHT_SEND, 1))
	servers[domain] = server;
    }
  else
    server = servers[domain];

  if (server == MACH_PORT_NULL && errno == ENOENT)
    /* If the server node is absent, we don't support that protocol.  */
    __hurd_fail (EAFNOSUPPORT);

  __mutex_unlock (&lock);
  HURD_CRITICAL_END;
  if (server == MACH_PORT_NULL && errno == EINTR)
    /* Got a signal while inside an RPC of the critical section, retry again */
    goto retry;

  return server;
}

static void attribute_used_retain
init (void)
{
  int i;

  __mutex_init (&lock);

  for (i = 0; i <= max_domain; ++i)
    servers[i] = MACH_PORT_NULL;
}
SET_RELHOOK (_hurd_preinit_hook, init);

/* If another thread was looking up a server when this task was made by fork,
   nobody will release the lock here, and a change of authentication needs it.
   That thread may have been changing the table, so begin a new one.  */
static void attribute_used_retain
fork_child_servers (void)
{
  if (__mutex_trylock (&lock))
    __mutex_unlock (&lock);
  else
    {
      __mutex_init (&lock);
      servers = NULL;
      max_domain = -1;
    }
}
text_set_element (_hurd_fork_child_hook, fork_child_servers);
