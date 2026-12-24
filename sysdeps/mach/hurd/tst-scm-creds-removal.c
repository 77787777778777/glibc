/* SCM_CREDS which cannot be believed is taken out; the data and the
   descriptors arrive all the same.  A receiver which fails keeps nothing.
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

/* A program may send what it likes to a socket, so these messages are built
   by hand and sent with the socket protocol, not with sendmsg.  */

#include <errno.h>
#include <fcntl.h>
#include <hurd.h>
#include <hurd/auth_request.h>
#include <hurd/socket.h>
#include <mach.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <unistd.h>

#include <support/check.h>
#include <support/xunistd.h>

/* What is wrong with the credentials.  */
enum wrong
{
  NOTHING,
  FALSE_IDS,
  NEGATIVE_GROUPS,
  TOO_MANY_GROUPS,
  CUT_OFF,
};

/* CONTROL lists the control messages: 'C' for credentials, 'R' for one
   descriptor.  PORTS lists what is passed with them: 'V' a port on which the
   sender has authenticated, 'D' one on which nobody does and which dies, 'F'
   the port of a descriptor.  ROOM, if not zero, is the size of the receiver's
   control buffer.  */
struct kind
{
  const char *what;
  const char *control;
  const char *ports;
  enum wrong wrong;
  int creds, descriptors;
  size_t room;
};

static const struct kind kinds[] =
{
  { "as a sender sends it", "C", "V", NOTHING, 1, 0 },
  { "as a sender sends it, with a descriptor", "CR", "VF", NOTHING, 1, 1 },
  { "credentials and no port", "C", "", NOTHING, 0, 0 },
  { "credentials, then a descriptor, one port", "CR", "F", NOTHING, 0, 1 },
  { "a descriptor, then credentials, one port", "RC", "F", NOTHING, 0, 1 },
  { "a port too many", "C", "VF", NOTHING, 0, 0 },
  { "a port which nobody authenticates", "C", "D", NOTHING, 0, 0 },
  { "false identifiers", "C", "V", FALSE_IDS, 0, 0 },
  { "false identifiers, then a descriptor", "CR", "VF", FALSE_IDS, 0, 1 },
  { "a descriptor, then false identifiers", "RC", "FV", FALSE_IDS, 0, 1 },
  { "a negative number of groups", "C", "V", NEGATIVE_GROUPS, 0, 0 },
  { "more groups than there is room for", "C", "V", TOO_MANY_GROUPS, 0, 0 },
  { "a cut-off structure", "C", "V", CUT_OFF, 0, 0 },
  { "no room for the descriptor", "CR", "VF", NOTHING, 1, 0,
    CMSG_SPACE (sizeof (struct cmsgcred)) },
  { "room for a header and no more", "C", "V", NOTHING, 0, 0, 12 },
};

union control
{
  struct cmsghdr header;
  char buf[CMSG_SPACE (sizeof (struct cmsgcred))
	   + 3 * CMSG_SPACE (sizeof (int))];
};

static unsigned int
port_names (void)
{
  mach_port_t *names;
  mach_port_type_t *types;
  mach_msg_type_number_t n, m;
  TEST_COMPARE (mach_port_names (mach_task_self (), &names, &n, &types, &m),
		0);
  vm_deallocate (mach_task_self (), (vm_address_t) names, n * sizeof *names);
  vm_deallocate (mach_task_self (), (vm_address_t) types, m * sizeof *types);
  return n;
}

static int
open_descriptors (void)
{
  int n = 0;
  for (int fd = 0; fd < 256; ++fd)
    n += fcntl (fd, F_GETFD) != -1;
  return n;
}

/* A port of our own.  If AUTHENTICATE, ask the auth server to vouch for us on
   it, as sendmsg does.  */
static mach_port_t
our_port (int authenticate)
{
  mach_port_t port = mach_reply_port ();
  TEST_COMPARE (mach_port_insert_right (mach_task_self (), port, port,
					MACH_MSG_TYPE_MAKE_SEND), 0);
  if (authenticate)
    {
      auth_t auth = getauth ();
      mach_port_t reply = mach_reply_port ();
      TEST_COMPARE (auth_user_authenticate_request
		    (auth, reply, MACH_MSG_TYPE_MAKE_SEND_ONCE,
		     port, MACH_MSG_TYPE_COPY_SEND), 0);
      mach_port_mod_refs (mach_task_self (), reply, MACH_PORT_RIGHT_RECEIVE,
			  -1);
      mach_port_deallocate (mach_task_self (), auth);
    }
  return port;
}

static void
drop (mach_port_t port)
{
  TEST_COMPARE (mach_port_mod_refs (mach_task_self (), port,
				    MACH_PORT_RIGHT_RECEIVE, -1), 0);
}

/* Write at AT the control message WHICH: 'C' for credentials, WRONG in the
   way said, 'R' for one descriptor, 'X' for one of the sender's own, with the
   level SOL_SOCKET and the type -1.  Return the place of the next one.  */
static char *
add_message (char *at, char which, enum wrong wrong)
{
  struct cmsghdr *h = (struct cmsghdr *) at;
  h->cmsg_level = SOL_SOCKET;
  if (which != 'C')
    {
      h->cmsg_type = which == 'R' ? SCM_RIGHTS : -1;
      h->cmsg_len = CMSG_LEN (sizeof (int));
      return at + CMSG_SPACE (sizeof (int));
    }

  struct cmsgcred cred = { .cmcred_pid = getpid (),
			   .cmcred_uid = getuid (),
			   .cmcred_euid = geteuid (),
			   .cmcred_gid = getgid () };
  if (wrong == FALSE_IDS)
    cred.cmcred_uid = cred.cmcred_euid = 4321;
  else if (wrong == NEGATIVE_GROUPS)
    cred.cmcred_ngroups = -1;
  else if (wrong == TOO_MANY_GROUPS)
    cred.cmcred_ngroups = 1000;
  h->cmsg_type = SCM_CREDS;
  h->cmsg_len = CMSG_LEN (wrong == CUT_OFF ? 8 : sizeof cred);
  memcpy (CMSG_DATA (h), &cred, sizeof cred);
  return at + CMSG_SPACE (sizeof cred);
}

static void
once (const struct kind *k, const int sv[2], const int pipefd[2])
{
  union control control;
  char *at = control.buf;
  mach_port_t ports[2], vouched = MACH_PORT_NULL, dies = MACH_PORT_NULL;
  unsigned int nports = 0;

  memset (&control, 0, sizeof control);
  for (const char *c = k->control; *c != '\0'; ++c)
    at = add_message (at, *c, k->wrong);

  for (const char *p = k->ports; *p != '\0'; ++p)
    if (*p == 'F')
      ports[nports++] = getdport (pipefd[1]);
    else if (*p == 'V')
      ports[nports++] = vouched = our_port (1);
    else
      ports[nports++] = dies = our_port (0);

  mach_port_t sock = getdport (sv[0]);
  vm_size_t amount;
  TEST_COMPARE (socket_send (sock, MACH_PORT_NULL, 0, "x", 1, ports,
			     MACH_MSG_TYPE_COPY_SEND, nports, control.buf,
			     at - control.buf, &amount), 0);
  mach_port_deallocate (mach_task_self (), sock);
  for (unsigned int i = 0; i < nports; ++i)
    mach_port_deallocate (mach_task_self (), ports[i]);
  if (dies != MACH_PORT_NULL)
    drop (dies);

  char byte = 0;
  struct iovec iov = { &byte, 1 };
  union control got;
  struct msghdr msg = { .msg_iov = &iov, .msg_iovlen = 1,
			.msg_control = got.buf,
			.msg_controllen
			  = k->room != 0 ? k->room : sizeof got.buf };
  int creds = 0, descriptors = 0;

  TEST_COMPARE (recvmsg (sv[1], &msg, 0), 1);
  TEST_COMPARE (byte, 'x');
  for (struct cmsghdr *c = CMSG_FIRSTHDR (&msg); c != NULL;
       c = CMSG_NXTHDR (&msg, c))
    if (c->cmsg_level == SOL_SOCKET && c->cmsg_type == SCM_CREDS)
      {
	struct cmsgcred cred;
	memcpy (&cred, CMSG_DATA (c), sizeof cred);
	TEST_COMPARE (cred.cmcred_uid, getuid ());
	++creds;
      }
    else if (c->cmsg_level == SOL_SOCKET && c->cmsg_type == SCM_RIGHTS)
      {
	int fd;
	char echo = 0;
	memcpy (&fd, CMSG_DATA (c), sizeof fd);
	TEST_COMPARE (write (fd, "p", 1), 1);
	TEST_COMPARE (read (pipefd[0], &echo, 1), 1);
	TEST_COMPARE (echo, 'p');
	xclose (fd);
	++descriptors;
      }
  TEST_VERIFY (msg.msg_controllen
	       <= (k->room != 0 ? k->room : sizeof got.buf));
  TEST_COMPARE (creds, k->creds);
  TEST_COMPARE (descriptors, k->descriptors);

  if (vouched != MACH_PORT_NULL)
    drop (vouched);
}

/* A message of each kind, a few times, in a process of its own, so that one
   which ends or blocks the receiver fails alone.  */
static void
run (const struct kind *k)
{
  pid_t pid = xfork ();
  if (pid == 0)
    {
      int sv[2], pipefd[2];
      unsigned int ports = 0;
      int descriptors = 0;

      alarm (10);
      TEST_COMPARE (socketpair (AF_UNIX, SOCK_STREAM, 0, sv), 0);
      xpipe (pipefd);
      /* Once to have the ports which stay, then five times counted.  */
      for (int i = 0; i < 6; ++i)
	{
	  if (i == 1)
	    {
	      ports = port_names ();
	      descriptors = open_descriptors ();
	    }
	  once (k, sv, pipefd);
	}
      TEST_COMPARE (port_names (), ports);
      TEST_COMPARE (open_descriptors (), descriptors);
      _exit (0);
    }
  int status;
  xwaitpid (pid, &status, 0);
  if (status != 0)
    {
      support_record_failure ();
      printf ("error: %s: the receiver ended with status %#x\n", k->what,
	      status);
    }
}

/* A sender which has exited can no longer be asked about.  */
static void
exited_sender (void)
{
  pid_t receiver = xfork ();
  if (receiver == 0)
    {
      int sv[2];
      alarm (10);
      TEST_COMPARE (socketpair (AF_UNIX, SOCK_STREAM, 0, sv), 0);

      char byte = 'x';
      struct iovec iov = { &byte, 1 };
      union control control;
      struct msghdr msg = { .msg_iov = &iov, .msg_iovlen = 1,
			    .msg_control = control.buf,
			    .msg_controllen
			      = CMSG_SPACE (sizeof (struct cmsgcred)) };
      pid_t sender = xfork ();
      if (sender == 0)
	{
	  memset (&control, 0, sizeof control);
	  control.header.cmsg_level = SOL_SOCKET;
	  control.header.cmsg_type = SCM_CREDS;
	  control.header.cmsg_len = CMSG_LEN (sizeof (struct cmsgcred));
	  TEST_COMPARE (sendmsg (sv[0], &msg, 0), 1);
	  _exit (0);
	}
      int status;
      xwaitpid (sender, &status, 0);
      TEST_COMPARE (status, 0);

      byte = 0;
      msg.msg_controllen = sizeof control.buf;
      TEST_COMPARE (recvmsg (sv[1], &msg, 0), 1);
      TEST_COMPARE (byte, 'x');
      TEST_VERIFY (CMSG_FIRSTHDR (&msg) == NULL);
      _exit (0);
    }
  int status;
  xwaitpid (receiver, &status, 0);
  if (status != 0)
    {
      support_record_failure ();
      printf ("error: a sender which has exited: the receiver ended with"
	      " status %#x\n", status);
    }
}

/* The second descriptor cannot be had, so recvmsg fails.  Nothing of what
   was passed stays, wherever the credentials and messages of the sender's own
   are among it.  */
static void
full_table (const char *messages)
{
  pid_t receiver = xfork ();
  if (receiver == 0)
    {
      int sv[2];
      unsigned int ports = 0;
      int descriptors = 0;
      struct rlimit limit;

      alarm (10);
      TEST_COMPARE (socketpair (AF_UNIX, SOCK_STREAM, 0, sv), 0);
      TEST_COMPARE (getrlimit (RLIMIT_NOFILE, &limit), 0);
      limit.rlim_cur = 64;
      TEST_COMPARE (setrlimit (RLIMIT_NOFILE, &limit), 0);

      for (int i = 0; i < 6; ++i)
	{
	  if (i == 1)
	    {
	      ports = port_names ();
	      descriptors = open_descriptors ();
	    }

	  union control control;
	  char *at = control.buf;
	  mach_port_t passed[3], vouched = MACH_PORT_NULL;
	  unsigned int npassed = 0;

	  memset (&control, 0, sizeof control);
	  for (const char *c = messages; *c != '\0'; ++c)
	    {
	      at = add_message (at, *c, NOTHING);
	      if (*c == 'C')
		passed[npassed++] = vouched = our_port (1);
	      else if (*c == 'R')
		{
		  /* A pipe of which only the message holds an end.  */
		  int fds[2];
		  xpipe (fds);
		  passed[npassed++] = getdport (fds[1]);
		  xclose (fds[0]);
		  xclose (fds[1]);
		}
	    }

	  mach_port_t sock = getdport (sv[0]);
	  vm_size_t amount;
	  TEST_COMPARE (socket_send (sock, MACH_PORT_NULL, 0, "x", 1, passed,
				     MACH_MSG_TYPE_COPY_SEND, npassed,
				     control.buf, at - control.buf, &amount),
			0);
	  mach_port_deallocate (mach_task_self (), sock);
	  for (unsigned int j = 0; j < npassed; ++j)
	    mach_port_deallocate (mach_task_self (), passed[j]);

	  /* Leave room for one descriptor.  */
	  int fill[1024], n = 0;
	  while (n < 1024 && (fill[n] = dup (sv[1])) != -1)
	    ++n;
	  TEST_COMPARE (errno, EMFILE);
	  xclose (fill[--n]);

	  char byte;
	  struct iovec iov = { &byte, 1 };
	  union control got;
	  struct msghdr msg = { .msg_iov = &iov, .msg_iovlen = 1,
				.msg_control = got.buf,
				.msg_controllen = sizeof got.buf };
	  TEST_COMPARE (recvmsg (sv[1], &msg, 0), -1);
	  TEST_COMPARE (errno, EMFILE);

	  while (n > 0)
	    xclose (fill[--n]);
	  if (vouched != MACH_PORT_NULL)
	    drop (vouched);
	}
      TEST_COMPARE (port_names (), ports);
      TEST_COMPARE (open_descriptors (), descriptors);
      _exit (0);
    }
  int status;
  xwaitpid (receiver, &status, 0);
  if (status != 0)
    {
      support_record_failure ();
      printf ("error: a full table, %s: the receiver ended with status %#x\n",
	      messages, status);
    }
}

static int
do_test (void)
{
  for (size_t i = 0; i < sizeof kinds / sizeof kinds[0]; ++i)
    run (&kinds[i]);
  exited_sender ();
  full_table ("XCRR");
  full_table ("RRC");
  return 0;
}

#include <support/test-driver.c>
