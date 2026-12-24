/* recvmsg takes no more descriptors than were passed or than there is room
   for, and leaves nothing behind when it fails.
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
#include <fcntl.h>
#include <hurd.h>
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

#define FDS 3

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

/* Send one byte on SOCK with a SCM_RIGHTS message which says it holds CLAIMED
   descriptors, and with PASSED ports for the write end of the pipe.  A
   program may send what it likes, so the library's sendmsg is not used.  */
static void
send_claiming (int sock, int pipe_write, unsigned int claimed,
	       unsigned int passed)
{
  union
  {
    struct cmsghdr header;
    char buf[CMSG_SPACE (FDS * sizeof (int))];
  } control;
  mach_port_t ports[FDS];
  vm_size_t amount;
  mach_port_t port = getdport (sock);

  TEST_VERIFY (port != MACH_PORT_NULL);
  memset (&control, 0, sizeof control);
  control.header.cmsg_level = SOL_SOCKET;
  control.header.cmsg_type = SCM_RIGHTS;
  control.header.cmsg_len = CMSG_LEN (claimed * sizeof (int));
  for (unsigned int i = 0; i < passed; ++i)
    ports[i] = getdport (pipe_write);
  TEST_COMPARE (socket_send (port, MACH_PORT_NULL, 0, "x", 1, ports,
			     MACH_MSG_TYPE_COPY_SEND, passed, control.buf,
			     sizeof control.buf, &amount), 0);
  for (unsigned int i = 0; i < passed; ++i)
    mach_port_deallocate (mach_task_self (), ports[i]);
  mach_port_deallocate (mach_task_self (), port);
}

/* The same through sendmsg, with the N descriptors FDS says.  */
static void
send_descriptors (int sock, const int *fds, unsigned int n)
{
  char byte = 'x';
  struct iovec iov = { &byte, 1 };
  union
  {
    struct cmsghdr header;
    char buf[CMSG_SPACE (FDS * sizeof (int))];
  } control;
  struct msghdr msg = { .msg_iov = &iov, .msg_iovlen = 1,
			.msg_control = control.buf,
			.msg_controllen = CMSG_SPACE (n * sizeof (int)) };

  memset (&control, 0, sizeof control);
  control.header.cmsg_level = SOL_SOCKET;
  control.header.cmsg_type = SCM_RIGHTS;
  control.header.cmsg_len = CMSG_LEN (n * sizeof (int));
  memcpy (CMSG_DATA (&control.header), fds, n * sizeof (int));
  TEST_COMPARE (sendmsg (sock, &msg, 0), 1);
}

static void
send_honestly (int sock, int pipe_write, unsigned int n)
{
  int fds[FDS];
  for (unsigned int i = 0; i < n; ++i)
    fds[i] = pipe_write;
  send_descriptors (sock, fds, n);
}

/* Receive on SOCK with room for ROOM descriptors, or with control data of
   BYTES if that is not zero, and expect WANT descriptors, each usable, and
   MSG_CTRUNC if CUT.  Bytes behind the control buffer must stay as they are,
   and nothing may be left over.  */
static void
receive (int sock, int pipe_read, unsigned int room, size_t bytes,
	 unsigned int want, int cut)
{
  struct
  {
    union
    {
      struct cmsghdr header;
      char buf[CMSG_SPACE (FDS * sizeof (int))];
    } control;
    char guard[64];
  } space;
  char byte = 0;
  struct iovec iov = { &byte, 1 };
  struct msghdr msg = { .msg_iov = &iov, .msg_iovlen = 1,
			.msg_control = space.control.buf };
  unsigned int got = 0;

  memset (&space, 0x5a, sizeof space);
  /* With less room than for all, not even the padding is there.  */
  size_t given = (bytes != 0 ? bytes
		  : room == FDS ? CMSG_SPACE (room * sizeof (int))
		  : CMSG_LEN (room * sizeof (int)));
  msg.msg_controllen = given;
  char *end = space.control.buf + given;

  TEST_COMPARE (recvmsg (sock, &msg, 0), 1);
  TEST_COMPARE (byte, 'x');
  TEST_COMPARE ((msg.msg_flags & MSG_CTRUNC) != 0, cut);
  TEST_VERIFY (msg.msg_controllen <= given);
  for (char *p = end; p < (char *) &space + sizeof space; ++p)
    TEST_COMPARE (*p, 0x5a);

  struct cmsghdr *c = CMSG_FIRSTHDR (&msg);
  if (c != NULL && c->cmsg_type == SCM_RIGHTS)
    {
      int fds[FDS];
      got = (c->cmsg_len - CMSG_LEN (0)) / sizeof (int);
      TEST_VERIFY (got <= FDS);
      memcpy (fds, CMSG_DATA (c), got * sizeof (int));
      for (unsigned int i = 0; i < got; ++i)
	{
	  char echo = 0;
	  TEST_COMPARE (write (fds[i], "p", 1), 1);
	  TEST_COMPARE (read (pipe_read, &echo, 1), 1);
	  TEST_COMPARE (echo, 'p');
	  xclose (fds[i]);
	}
    }
  TEST_COMPARE (got, want);
}

struct kind
{
  const char *what;
  /* What the message says and what is passed with it, or -1 for sendmsg.  */
  unsigned int claimed, passed;
  int honest;
  unsigned int room, want;
  int cut;
  /* If not zero, the size of the control buffer, instead of ROOM.  */
  size_t bytes;
};

static const struct kind kinds[] =
{
  { "all of three", 3, 3, 1, 3, 3, 0 },
  { "three into room for one", 3, 3, 1, 1, 1, 1 },
  { "two claimed, one passed", 2, 1, 0, 3, 1, 1 },
  { "one claimed, none passed", 1, 0, 0, 3, 0, 1 },
  { "a thousand claimed, one passed", 1000, 1, 0, 3, 1, 1 },
  /* A header fits, the start of its data does not.  */
  { "control data of 12 bytes", 1, 1, 1, 0, 0, 1, 12 },
  { "control data of 15 bytes", 1, 1, 1, 0, 0, 1, 15 },
};

/* A message of each kind, a few times, in a process of its own, so that one
   which ends or blocks the receiver fails alone.  */
static void
run (const struct kind *k)
{
  pid_t pid = xfork ();
  if (pid == 0)
    {
      int sv[2], pipefd[2];
      alarm (10);
      TEST_COMPARE (socketpair (AF_UNIX, SOCK_STREAM, 0, sv), 0);
      xpipe (pipefd);

      /* Once to have the ports which stay, then five times counted.  */
      unsigned int ports = 0;
      int descriptors = 0;
      for (int i = 0; i < 6; ++i)
	{
	  if (i == 1)
	    {
	      ports = port_names ();
	      descriptors = open_descriptors ();
	    }
	  if (k->honest)
	    send_honestly (sv[0], pipefd[1], k->claimed);
	  else
	    send_claiming (sv[0], pipefd[1], k->claimed, k->passed);
	  receive (sv[1], pipefd[0], k->room, k->bytes, k->want, k->cut);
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

/* A descriptor which cannot be had, here for want of room in the table, makes
   recvmsg fail; nothing of what was passed stays.  */
static void
full_table (void)
{
  pid_t pid = xfork ();
  if (pid == 0)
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

	  /* Pipes of which only the message holds an end, so that a port
	     which stays is a name which stays.  */
	  int ends[FDS], pipes[FDS][2];
	  for (int j = 0; j < FDS; ++j)
	    {
	      xpipe (pipes[j]);
	      ends[j] = pipes[j][1];
	    }
	  send_descriptors (sv[0], ends, FDS);
	  for (int j = 0; j < FDS; ++j)
	    {
	      xclose (pipes[j][0]);
	      xclose (pipes[j][1]);
	    }

	  /* Leave room for one descriptor.  */
	  int fill[1024], n = 0;
	  while (n < 1024 && (fill[n] = dup (sv[1])) != -1)
	    ++n;
	  TEST_COMPARE (errno, EMFILE);
	  xclose (fill[--n]);

	  char byte;
	  struct iovec iov = { &byte, 1 };
	  union
	  {
	    struct cmsghdr header;
	    char buf[CMSG_SPACE (FDS * sizeof (int))];
	  } control;
	  struct msghdr msg = { .msg_iov = &iov, .msg_iovlen = 1,
				.msg_control = control.buf,
				.msg_controllen = sizeof control.buf };
	  TEST_COMPARE (recvmsg (sv[1], &msg, 0), -1);
	  TEST_COMPARE (errno, EMFILE);

	  while (n > 0)
	    xclose (fill[--n]);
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
      printf ("error: a full descriptor table: the receiver ended with status"
	      " %#x\n", status);
    }
}

static int
do_test (void)
{
  for (size_t i = 0; i < sizeof kinds / sizeof kinds[0]; ++i)
    run (&kinds[i]);
  full_table ();
  return 0;
}

#include <support/test-driver.c>
