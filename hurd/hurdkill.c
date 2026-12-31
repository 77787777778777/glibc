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
#include <stddef.h>
#include <sys/types.h>
#include <signal.h>
#include <string.h>
#include <hurd.h>
#include <hurd/port.h>
#include <hurd/signal.h>
#include <hurd/msg.h>
#include <mach/mig_support.h>
#include <mach/notify.h>

/* msg_sig_post and its reply, from hurd/msg.defs.  */
#define RPCID_SIG_POST 23000
#define RPCID_SIG_POST_REPLY 23100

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

  memset (&message, 0, sizeof message);
  in->head.msgh_bits = MACH_MSGH_BITS_COMPLEX
    | MACH_MSGH_BITS (MACH_MSG_TYPE_COPY_SEND, MACH_MSG_TYPE_MAKE_SEND_ONCE);
  in->head.msgh_size = sizeof *in;
  in->head.msgh_remote_port = msgport;
  reply_port = __mig_get_reply_port ();
  in->head.msgh_local_port = reply_port;
  in->head.msgh_id = RPCID_SIG_POST;

  in->signaltype.msgt_name = MACH_MSG_TYPE_INTEGER_32;
  in->signaltype.msgt_size = 32;
  in->signaltype.msgt_number = 1;
  in->signaltype.msgt_inline = TRUE;
  in->signaltype.msgt_unused = 0;
  in->signal = sig;

  in->sigcodetype.msgt_name = MACH_MSG_TYPE_INTEGER_32;
  in->sigcodetype.msgt_size = 32;
  in->sigcodetype.msgt_number = 1;
  in->sigcodetype.msgt_inline = TRUE;
  in->sigcodetype.msgt_unused = 0;
  in->sigcode = sigcode;

  in->refporttype.msgt_name = MACH_MSG_TYPE_COPY_SEND;
  in->refporttype.msgt_size = 8 * sizeof (mach_port_name_inlined_t);
  in->refporttype.msgt_number = 1;
  in->refporttype.msgt_inline = TRUE;
  in->refporttype.msgt_unused = 0;
  in->refport.name = refport;

  mr = __mach_msg (&in->head, MACH_SEND_MSG | MACH_SEND_TIMEOUT,
		   sizeof *in, 0, MACH_PORT_NULL, *limit, MACH_PORT_NULL);
  if (mr == MACH_SEND_TIMED_OUT || mr == MACH_SEND_INTERRUPTED)
    {
      /* The message was not taken.  A pseudo-receive has left a new send
	 right to the destination in msgh_remote_port, a send-once right
	 made from the reply port in msgh_local_port and the reference
	 port's send right in the message: give them back.  */
      if (MACH_PORT_VALID (in->head.msgh_remote_port))
	__mach_port_deallocate (__mach_task_self (), in->head.msgh_remote_port);
      if (MACH_PORT_VALID (in->head.msgh_local_port))
	__mach_port_deallocate (__mach_task_self (), in->head.msgh_local_port);
      if (MACH_PORT_VALID (in->refport.name))
	__mach_port_deallocate (__mach_task_self (), in->refport.name);
      __mig_dealloc_reply_port (reply_port);
      if (mr == MACH_SEND_TIMED_OUT)
	{
	  *limit = 0;
	  return EAGAIN;
	}
      return mr;
    }
  if (mr != MACH_MSG_SUCCESS)
    {
      __mig_dealloc_reply_port (reply_port);
      return mr;
    }

  if (*limit == 0)
    {
      /* No time left in this call for an answer.  */
      __mig_dealloc_reply_port (reply_port);
      return 0;
    }

  mr = __mach_msg (&out->head, MACH_RCV_MSG | MACH_RCV_TIMEOUT,
		   0, sizeof *out, reply_port, *limit, MACH_PORT_NULL);
  if (mr == MACH_RCV_TIMED_OUT)
    {
      /* It is in the queue.  */
      *limit = 0;
      __mig_dealloc_reply_port (reply_port);
      return 0;
    }
  if (mr != MACH_MSG_SUCCESS)
    {
      __mig_dealloc_reply_port (reply_port);
      return mr;
    }
  __mig_put_reply_port (reply_port);

  if (out->head.msgh_id == MACH_NOTIFY_SEND_ONCE)
    return MIG_SERVER_DIED;
  if (out->head.msgh_id != RPCID_SIG_POST_REPLY)
    {
      __mig_dealloc_reply_port (reply_port);
      return MIG_REPLY_MISMATCH;
    }
  if ((out->head.msgh_bits & MACH_MSGH_BITS_COMPLEX)
      || out->head.msgh_size < (offsetof (struct hurdkill_reply, retcode)
				+ sizeof out->retcode))
    {
      /* Any process may answer; do not keep what it sends us.  */
      __mach_msg_destroy (&out->head);
      return MIG_TYPE_ERROR;
    }
  return out->retcode;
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
