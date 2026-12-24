/* SCM_CREDS tells the receiver who the sender is.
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
#include <grp.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include <support/check.h>
#include <support/xunistd.h>

union control
{
  struct cmsghdr header;
  char buf[CMSG_SPACE (sizeof (struct cmsgcred)) + CMSG_SPACE (sizeof (int))];
};

/* Where the descriptor is, if one is sent along.  */
enum rights { NONE, FIRST, LAST };

static void
add (struct msghdr *msg, struct cmsghdr **cmsg, int type, const void *data,
     size_t size)
{
  struct cmsghdr *c = *cmsg;
  c->cmsg_level = SOL_SOCKET;
  c->cmsg_type = type;
  c->cmsg_len = CMSG_LEN (size);
  memcpy (CMSG_DATA (c), data, size);
  msg->msg_controllen += CMSG_SPACE (size);
  *cmsg = (struct cmsghdr *) ((char *) c + CMSG_SPACE (size));
}

/* Send a byte on FD with a SCM_CREDS message holding CLAIMED, and stay until
   the receiver is done.  */
static void
sender (int fd, const struct cmsgcred *claimed, enum rights rights, int passed)
{
  char byte = 'x';
  struct iovec iov = { &byte, 1 };
  union control control;
  struct msghdr msg = { .msg_iov = &iov, .msg_iovlen = 1,
			.msg_control = control.buf };
  struct cmsghdr *cmsg = &control.header;

  memset (&control, 0, sizeof control);
  if (rights == FIRST)
    add (&msg, &cmsg, SCM_RIGHTS, &passed, sizeof passed);
  add (&msg, &cmsg, SCM_CREDS, claimed, sizeof *claimed);
  if (rights == LAST)
    add (&msg, &cmsg, SCM_RIGHTS, &passed, sizeof passed);

  TEST_COMPARE (sendmsg (fd, &msg, 0), 1);
  TEST_COMPARE (read (fd, &byte, 1), 1);
}

/* Receive on FD from the process PID, whose identifiers are UID and GID, and
   check what arrives.  PIPE_END reads what is written to a passed
   descriptor.  */
static void
receiver (int fd, pid_t pid, uid_t uid, gid_t gid, enum rights rights,
	  int pipe_end)
{
  char byte = 0;
  struct iovec iov = { &byte, 1 };
  union control control;
  struct msghdr msg = { .msg_iov = &iov, .msg_iovlen = 1,
			.msg_control = control.buf,
			.msg_controllen = sizeof control.buf };
  int creds = 0, descriptors = 0;

  TEST_COMPARE (recvmsg (fd, &msg, 0), 1);
  TEST_COMPARE (byte, 'x');

  for (struct cmsghdr *c = CMSG_FIRSTHDR (&msg); c != NULL;
       c = CMSG_NXTHDR (&msg, c))
    if (c->cmsg_level == SOL_SOCKET && c->cmsg_type == SCM_CREDS)
      {
	struct cmsgcred cred;
	memcpy (&cred, CMSG_DATA (c), sizeof cred);
	TEST_COMPARE (cred.cmcred_pid, pid);
	TEST_COMPARE (cred.cmcred_uid, uid);
	TEST_COMPARE (cred.cmcred_euid, uid);
	TEST_COMPARE (cred.cmcred_gid, gid);
	++creds;
      }
    else if (c->cmsg_level == SOL_SOCKET && c->cmsg_type == SCM_RIGHTS)
      {
	int passed;
	char got = 0;
	memcpy (&passed, CMSG_DATA (c), sizeof passed);
	TEST_COMPARE (write (passed, "p", 1), 1);
	TEST_COMPARE (read (pipe_end, &got, 1), 1);
	TEST_COMPARE (got, 'p');
	xclose (passed);
	++descriptors;
      }

  TEST_COMPARE (creds, 1);
  TEST_COMPARE (descriptors, rights == NONE ? 0 : 1);
  TEST_COMPARE (write (fd, "y", 1), 1);
}

static void
once (uid_t uid, gid_t gid, const struct cmsgcred *claimed, enum rights rights)
{
  int sv[2], pipefd[2];
  TEST_COMPARE (socketpair (AF_UNIX, SOCK_STREAM, 0, sv), 0);
  xpipe (pipefd);

  pid_t pid = xfork ();
  if (pid == 0)
    {
      if (uid != getuid ())
	{
	  TEST_COMPARE (setgroups (0, NULL), 0);
	  TEST_COMPARE (setgid (gid), 0);
	  TEST_COMPARE (setuid (uid), 0);
	}
      sender (sv[0], claimed, rights, pipefd[1]);
      _exit (0);
    }

  receiver (sv[1], pid, uid, gid, rights, pipefd[0]);
  int status;
  xwaitpid (pid, &status, 0);
  TEST_COMPARE (status, 0);

  xclose (sv[0]);
  xclose (sv[1]);
  xclose (pipefd[0]);
  xclose (pipefd[1]);
}

static int
do_test (void)
{
  /* Nothing filled in, and identifiers and a process which are not the
     sender's.  */
  static const struct cmsgcred zeroed;
  static const struct cmsgcred false_ones =
    { .cmcred_pid = 1, .cmcred_uid = 4321, .cmcred_euid = 4321,
      .cmcred_gid = 4321, .cmcred_ngroups = 1, .cmcred_groups = { 4321 } };
  const struct cmsgcred *claims[] = { &zeroed, &false_ones };

  for (int i = 0; i < 2; ++i)
    for (enum rights rights = NONE; rights <= LAST; ++rights)
      {
	once (getuid (), getgid (), claims[i], rights);
	/* A sender without root.  */
	if (getuid () == 0)
	  once (1000, 1000, claims[i], rights);
      }
  return 0;
}

#include <support/test-driver.c>
