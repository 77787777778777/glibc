/* Copyright (C) 1991-2026 Free Software Foundation, Inc.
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
#include <stdbool.h>
#include <stddef.h>
#include <sys/types.h>
#include <signal.h>
#include <string.h>
#include <hurd.h>
#include <hurd/port.h>
#include <hurd/signal.h>
#include <hurd/msg.h>
#include <mach/mig_errors.h>
#include <mach/notify.h>
#include <time.h>

/* msg_sig_post and its reply, from hurd/msg.defs.  */
#define RPCID_SIG_POST 23000
#define RPCID_SIG_POST_REPLY 23100

/* Put the time LIMIT milliseconds after now into DEADLINE, by the
   monotonic clock.  */
static void
deadline_after (mach_msg_timeout_t limit, struct timespec *deadline)
{
  __clock_gettime (CLOCK_MONOTONIC, deadline);
  deadline->tv_sec += limit / 1000;
  deadline->tv_nsec += (limit % 1000) * 1000000;
  if (deadline->tv_nsec >= 1000000000)
    {
      deadline->tv_sec++;
      deadline->tv_nsec -= 1000000000;
    }
}

/* The milliseconds from now to DEADLINE; zero when it has passed.  */
static mach_msg_timeout_t
time_left (const struct timespec *deadline)
{
  struct timespec now;
  time_t sec;
  long nsec;

  __clock_gettime (CLOCK_MONOTONIC, &now);
  sec = deadline->tv_sec - now.tv_sec;
  nsec = deadline->tv_nsec - now.tv_nsec;
  if (nsec < 0)
    {
      sec--;
      nsec += 1000000000;
    }
  if (sec < 0)
    return 0;
  return (mach_msg_timeout_t) (sec * 1000 + nsec / 1000000);
}

struct hurdkill_request
{
  mach_msg_header_t head;
  mach_msg_type_t signaltype;
  int signal;
  mach_msg_type_t sigcodetype;
  natural_t sigcode;
  mach_msg_type_t refporttype;
  mach_port_name_inlined_t refport;
};

struct hurdkill_reply
{
  mach_msg_header_t head;
  mach_msg_type_t retcodetype;
  kern_return_t retcode;
};

/* Put a sig_post to MSGPORT together in IN.  */
static void
make_request (struct hurdkill_request *in, mach_port_t msgport,
	      mach_port_t reply_port, int sig, natural_t sigcode,
	      mach_port_t refport)
{
  memset (in, 0, sizeof *in);
  in->head.msgh_bits = MACH_MSGH_BITS_COMPLEX
    | MACH_MSGH_BITS (MACH_MSG_TYPE_COPY_SEND, MACH_MSG_TYPE_MAKE_SEND_ONCE);
  in->head.msgh_size = sizeof *in;
  in->head.msgh_remote_port = msgport;
  in->head.msgh_local_port = reply_port;
  in->head.msgh_id = RPCID_SIG_POST;

  in->signaltype.msgt_name = MACH_MSG_TYPE_INTEGER_32;
  in->signaltype.msgt_size = 32;
  in->signaltype.msgt_number = 1;
  in->signaltype.msgt_inline = TRUE;
  in->signal = sig;

  in->sigcodetype.msgt_name = MACH_MSG_TYPE_INTEGER_32;
  in->sigcodetype.msgt_size = 32;
  in->sigcodetype.msgt_number = 1;
  in->sigcodetype.msgt_inline = TRUE;
  in->sigcode = sigcode;

  in->refporttype.msgt_name = MACH_MSG_TYPE_COPY_SEND;
  in->refporttype.msgt_size = 8 * sizeof (mach_port_name_inlined_t);
  in->refporttype.msgt_number = 1;
  in->refporttype.msgt_inline = TRUE;
  in->refport.name = refport;
}

/* Release the rights in IN, a message that the kernel has given back
   unsent: a send right to the destination, a send-once right made from the
   reply port, and a send right to the reference port.  */
static void
release_request (struct hurdkill_request *in)
{
  if (MACH_PORT_VALID (in->head.msgh_remote_port))
    __mach_port_deallocate (__mach_task_self (), in->head.msgh_remote_port);
  if (MACH_PORT_VALID (in->head.msgh_local_port))
    __mach_port_deallocate (__mach_task_self (), in->head.msgh_local_port);
  if (MACH_PORT_VALID (in->refport.name))
    __mach_port_deallocate (__mach_task_self (), in->refport.name);
}

/* Send one sig_post to MSGPORT, with a limit of *LIMIT milliseconds for
   sending and for the answer.  A process whose signal thread does not
   answer must not hold us; a full queue is EAGAIN (the signal is not in
   the queue then), and no answer within the time is success (the signal is
   in the queue, and as on Linux kill does not wait for the receiver).
   When sending or the answer has timed out, *LIMIT is set to 0: the next
   processes of a group are then only asked without waiting.  */
error_t
_hurd_sig_post_one (mach_port_t msgport, int sig, natural_t sigcode,
		    mach_port_t refport, mach_msg_timeout_t *limit)
{
  union
  {
    struct hurdkill_request request;
    struct hurdkill_reply reply;
  } message;
  struct hurdkill_request *in = &message.request;
  struct hurdkill_reply *out = &message.reply;
  mach_port_t reply_port;
  mach_msg_return_t mr;
  struct timespec deadline;
  bool given_back = false;
  error_t err;

  /* The answer gets a port of its own.  The clock is read meanwhile, and
     the kernel answers that on the port of this thread.  */
  reply_port = __mach_reply_port ();

  /* One limit for the send and one for the answer.  Each is a deadline:
     a signal can interrupt the wait, which then goes on with the time that
     is left.  */
  deadline_after (*limit, &deadline);
  make_request (in, msgport, reply_port, sig, sigcode, refport);
  /* When a signal is handled while the message waits for room, the kernel
     gives it back with rights of our own in it, and the next try takes them
     again.  */
  while ((mr = __mach_msg (&in->head,
			   MACH_SEND_MSG | MACH_SEND_TIMEOUT
			   | MACH_SEND_INTERRUPT,
			   sizeof *in, 0, MACH_PORT_NULL,
			   time_left (&deadline), MACH_PORT_NULL))
	 == MACH_SEND_INTERRUPTED)
    given_back = true;

  if (mr == MACH_SEND_TIMED_OUT)
    {
      release_request (in);
      *limit = 0;
      err = EAGAIN;
    }
  else if (mr != MACH_MSG_SUCCESS)
    {
      if (given_back)
	release_request (in);
      err = mr;
    }
  else if (*limit == 0)
    /* No time left in this call for an answer.  */
    err = 0;
  else
    {
      deadline_after (*limit, &deadline);
      do
	mr = __mach_msg (&out->head,
			 MACH_RCV_MSG | MACH_RCV_TIMEOUT | MACH_RCV_INTERRUPT,
			 0, sizeof *out, reply_port, time_left (&deadline),
			 MACH_PORT_NULL);
      while (mr == MACH_RCV_INTERRUPTED);

      if (mr == MACH_RCV_TIMED_OUT)
	{
	  /* It is in the queue.  */
	  *limit = 0;
	  err = 0;
	}
      else if (mr != MACH_MSG_SUCCESS)
	err = mr;
      else if (out->head.msgh_id == MACH_NOTIFY_SEND_ONCE)
	err = MIG_SERVER_DIED;
      else if (out->head.msgh_id != RPCID_SIG_POST_REPLY)
	{
	  __mach_msg_destroy (&out->head);
	  err = MIG_REPLY_MISMATCH;
	}
      else if ((out->head.msgh_bits & MACH_MSGH_BITS_COMPLEX)
	       || out->head.msgh_size < (offsetof (struct hurdkill_reply,
						   retcode)
					 + sizeof out->retcode))
	{
	  /* Any process may answer; do not keep what it sends us.  */
	  __mach_msg_destroy (&out->head);
	  err = MIG_TYPE_ERROR;
	}
      else
	err = out->retcode;
    }

  __mach_port_mod_refs (__mach_task_self (), reply_port,
			MACH_PORT_RIGHT_RECEIVE, -1);
  return err;
}

/* Send a `sig_post' RPC to process number PID.  If PID is zero,
   send the message to all processes in the current process's process group.
   If PID is < -1, send SIG to all processes in process group - PID.
   SIG and REFPORT are passed along in the request message.  */
error_t
_hurd_sig_post (pid_t pid, int sig, mach_port_t arg_refport)
{
  int delivered = 0;		/* Set when we deliver any signal.  */
  error_t err;
  mach_port_t proc;
  struct hurd_userlink ulink;
  mach_msg_timeout_t timeout = 1000;

  inline void kill_pid (pid_t pid) /* Kill one PID.  */
    {
      err = HURD_MSGPORT_RPC (__proc_getmsgport (proc, pid, &msgport),
			      (refport = arg_refport, 0), 0,
			      /* If no message port we cannot send signals.  */
			      msgport == MACH_PORT_NULL ? EPERM
			      /* A signal to ourselves has to be delivered
				 when we return: wait for the answer without
				 a limit, as before.  */
			      : pid == _hurd_pid
			      ? __msg_sig_post (msgport, sig, 0, refport)
			      : _hurd_sig_post_one (msgport, sig, 0, refport,
						    &timeout));
      if (! err)
	delivered = 1;
    }

  proc = _hurd_port_get (&_hurd_ports[INIT_PORT_PROC], &ulink);

  if (pid <= 0)
    {
      /* Send SIG to each process in pgrp (- PID).  */
      mach_msg_type_number_t npids = 10, i;
      pid_t pidsbuf[10], *pids = pidsbuf;

      err = __proc_getpgrppids (proc, - pid, &pids, &npids);
      if (!err)
	{
	  int self = 0;
	  for (i = 0; i < npids; ++i)
	    if (pids[i] == _hurd_pid)
	      /* We must do ourselves last so we are not suspended
		 and fail to suspend the other processes in the pgrp.  */
	      self = 1;
	    else
	      {
		kill_pid (pids[i]);
		if (err == ESRCH)
		  /* The process died already.  Ignore it.  */
		  err = 0;
	      }
	  if (pids != pidsbuf)
	    __vm_deallocate (__mach_task_self (),
			     (vm_address_t) pids, npids * sizeof (pids[0]));

	  if (self)
	    kill_pid (_hurd_pid);
	}
    }
  else
    kill_pid (pid);

  _hurd_port_free (&_hurd_ports[INIT_PORT_PROC], &ulink, proc);

  /* If we delivered no signals, but ERR is clear, this must mean that
     every kill_pid call failed with ESRCH, meaning all the processes in
     the pgrp died between proc_getpgrppids and kill_pid; in that case we
     fail with ESRCH.  */
  return delivered ? 0 : err ?: ESRCH;
}
weak_alias (_hurd_sig_post, hurd_sig_post)
