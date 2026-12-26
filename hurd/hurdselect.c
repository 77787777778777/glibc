/* Guts of both `select' and `poll' for Hurd.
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

#include <sys/time.h>
#include <sys/types.h>
#include <sys/poll.h>
#include <hurd.h>
#include <hurd/fd.h>
#include <hurd/io_request.h>
#include <mach_rpc.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>
#include <stdint.h>
#include <limits.h>
#include <time.h>
#include <sysdep-cancel.h>
#include <reltime-ms.h>

/* All user select types.  */
#define SELECT_ALL (SELECT_READ | SELECT_WRITE | SELECT_URG)

/* Used to record that a particular select rpc returned.  Must be distinct
   from SELECT_ALL (which better not have the high bit set).  */
#define SELECT_RETURNED ((SELECT_ALL << 1) & ~SELECT_ALL)
#define SELECT_ERROR (SELECT_RETURNED << 1)

/* How long the servers are given to answer, however short the time limit of
   the call: when one says that nothing is ready, those still to answer are
   waited for until the limit, and with a limit shorter than this for the
   difference longer.  A server which never answers must not hold the call; a
   longer value only costs time when a limit is short and a server does not
   answer.  */
#define SELECT_ANSWER_MS 100

/* Check the first NFDS descriptors either in POLLFDS (if nonnnull) or in
   each of READFDS, WRITEFDS, EXCEPTFDS that is nonnull.  If TIMEOUT is not
   NULL, time out after waiting the interval specified therein.  Returns
   the number of ready descriptors, or -1 for errors.  */
int
_hurd_select (int nfds,
	      struct pollfd *pollfds,
	      fd_set *readfds, fd_set *writefds, fd_set *exceptfds,
	      const struct timespec *timeout, const sigset_t *sigmask)
{
  int i;
  mach_port_t portset, sigport;
  /* How many of the descriptors have been asked.  */
  int asked = 0;
  int got, ready;
  static const struct timespec no_wait;
  error_t err;
  fd_set rfds, wfds, xfds;
  int firstfd, lastfd;
  mach_msg_id_t reply_msgid;
  mach_msg_timeout_t to;
  struct timespec ts;
  struct
    {
      struct hurd_userlink ulink;
      struct hurd_fd *cell;
      mach_port_t io_port;
      int type;
      mach_port_t reply_port;
      int error;
    } d[nfds];
  sigset_t oset;
  struct hurd_sigstate *ss = NULL;

  if (nfds < 0 || (pollfds == NULL && nfds > FD_SETSIZE))
    return __hurd_fail (EINVAL);

#define IO_SELECT_REPLY_MSGID (21012 + 100) /* XXX */
#define IO_SELECT_TIMEOUT_REPLY_MSGID (21031 + 100) /* XXX */

  if (timeout != NULL)
    {
      struct timespec now;

      if (timeout->tv_sec < 0 || ! valid_nanoseconds (timeout->tv_nsec))
	return __hurd_fail (EINVAL);

      err = __clock_gettime (CLOCK_REALTIME, &now);
      if (err)
	return -1;

      ts.tv_sec = now.tv_sec + timeout->tv_sec;
      ts.tv_nsec = now.tv_nsec + timeout->tv_nsec;

      if (ts.tv_nsec >= 1000000000)
	{
	  ts.tv_sec++;
	  ts.tv_nsec -= 1000000000;
	}

      if (ts.tv_sec < 0)
	ts.tv_sec = LONG_MAX; /* XXX */
    }

  if (sigmask)
    {
      /* Add a port to the portset for the case when we get the signal even
         before calling __mach_msg.  */

      sigport = __mach_reply_port ();

      ss = _hurd_self_sigstate ();
      _hurd_sigstate_lock (ss);
      /* And tell the signal thread to message us when a signal arrives.  */
      ss->suspended = sigport;
      _hurd_sigstate_unlock (ss);

      if (__sigprocmask (SIG_SETMASK, sigmask, &oset))
	{
	  _hurd_sigstate_lock (ss);
	  ss->suspended = MACH_PORT_NULL;
	  _hurd_sigstate_unlock (ss);
	  __mach_port_destroy (__mach_task_self (), sigport);
	  return -1;
	}
    }
  else
    sigport = MACH_PORT_NULL;

  if (pollfds)
    {
      int error = 0;
      /* Collect interesting descriptors from the user's `pollfd' array.
	 We do a first pass that reads the user's array before taking
	 any locks.  The second pass then only touches our own stack,
	 and gets the port references.  */

      for (i = 0; i < nfds; ++i)
	if (pollfds[i].fd >= 0)
	  {
	    int type = 0;
	    if (pollfds[i].events & POLLIN)
	      type |= SELECT_READ;
	    if (pollfds[i].events & POLLOUT)
	      type |= SELECT_WRITE;
	    if (pollfds[i].events & POLLPRI)
	      type |= SELECT_URG;

	    d[i].io_port = pollfds[i].fd;
	    d[i].type = type;
	  }
	else
	  {
	    /* To be passed over.  */
	    d[i].io_port = -1;
	    d[i].type = 0;
	  }

      HURD_CRITICAL_BEGIN;
      __mutex_lock (&_hurd_dtable_lock);

      /* A descriptor is looked up also when nothing is asked about it: a
	 bad one is reported whatever the events.  */
      for (i = 0; i < nfds; ++i)
	{
	  const int fd = (int) d[i].io_port;

	  if (fd < 0)
	    continue;

	  if (fd < _hurd_dtablesize)
	    {
	      d[i].cell = _hurd_dtable[fd];
	      if (d[i].cell != NULL)
		{
		  d[i].io_port = _hurd_port_get (&d[i].cell->port,
						 &d[i].ulink);
		  if (d[i].io_port != MACH_PORT_NULL)
		    {
		      if (d[i].type == 0)
			/* No request will go to it.  */
			_hurd_port_free (&d[i].cell->port, &d[i].ulink,
					 d[i].io_port);
		      continue;
		    }
		}
	    }

	  /* Bogus descriptor, make it EBADF already.  */
	  d[i].error = EBADF;
	  d[i].type = SELECT_ERROR;
	  error = 1;
	}

      __mutex_unlock (&_hurd_dtable_lock);
      HURD_CRITICAL_END;

      if (error)
	{
	  /* A bad descriptor is an event: ask the others with a time limit
	     which has passed, whether or not the caller gave one.  */
	  timeout = &no_wait;
	  err = __clock_gettime (CLOCK_REALTIME, &ts);
	  if (err)
	    {
	      /* Really bad luck.  */
	      err = errno;
	      HURD_CRITICAL_BEGIN;
	      __mutex_lock (&_hurd_dtable_lock);
	      while (i-- > 0)
		if (d[i].type & ~SELECT_ERROR != 0)
		  _hurd_port_free (&d[i].cell->port, &d[i].ulink,
				   d[i].io_port);
	      __mutex_unlock (&_hurd_dtable_lock);
	      HURD_CRITICAL_END;
	      if (sigmask)
		__sigprocmask (SIG_SETMASK, &oset, NULL);
	      errno = err;
	      return -1;
	    }
	}

      /* When every descriptor is negative or bad there is nothing to ask,
	 and we wait as without descriptors.  */
      for (i = 0; i < nfds; ++i)
	if (d[i].type != 0 && d[i].type != SELECT_ERROR)
	  break;
      if (i < nfds)
	{
	  firstfd = 0;
	  lastfd = nfds - 1;
	}
      else
	firstfd = lastfd = -1;
    }
  else
    {
      /* Collect interested descriptors from the user's fd_set arguments.
	 Use local copies so we can't crash from user bogosity.  */

      if (readfds == NULL)
	FD_ZERO (&rfds);
      else
	rfds = *readfds;
      if (writefds == NULL)
	FD_ZERO (&wfds);
      else
	wfds = *writefds;
      if (exceptfds == NULL)
	FD_ZERO (&xfds);
      else
	xfds = *exceptfds;

      HURD_CRITICAL_BEGIN;
      __mutex_lock (&_hurd_dtable_lock);

      /* Collect the ports for interesting FDs.  */
      firstfd = lastfd = -1;
      for (i = 0; i < nfds; ++i)
	{
	  int type = 0;
	  if (readfds != NULL && FD_ISSET (i, &rfds))
	    type |= SELECT_READ;
	  if (writefds != NULL && FD_ISSET (i, &wfds))
	    type |= SELECT_WRITE;
	  if (exceptfds != NULL && FD_ISSET (i, &xfds))
	    type |= SELECT_URG;
	  d[i].type = type;
	  if (type)
	    {
	      if (i < _hurd_dtablesize)
		{
		  d[i].cell = _hurd_dtable[i];
		  if (d[i].cell != NULL)
		    d[i].io_port = _hurd_port_get (&d[i].cell->port,
						   &d[i].ulink);
		}
	      if (i >= _hurd_dtablesize || d[i].cell == NULL ||
		  d[i].io_port == MACH_PORT_NULL)
		{
		  /* If one descriptor is bogus, we fail completely.  */
		  while (i-- > 0)
		    if (d[i].type != 0)
		      _hurd_port_free (&d[i].cell->port, &d[i].ulink,
				       d[i].io_port);
		  break;
		}
	      lastfd = i;
	      if (firstfd == -1)
		firstfd = i;
	    }
	}

      __mutex_unlock (&_hurd_dtable_lock);
      HURD_CRITICAL_END;

      if (i < nfds)
	{
	  if (sigmask)
	    __sigprocmask (SIG_SETMASK, &oset, NULL);
	  return __hurd_fail (EBADF);
	}

      if (nfds > _hurd_dtablesize)
	nfds = _hurd_dtablesize;
    }


  err = 0;
  got = 0;

  /* The requests sent below and the replies awaited after them both go by
     whether there is a time limit.  */
  reply_msgid = (timeout == NULL
		 ? IO_SELECT_REPLY_MSGID : IO_SELECT_TIMEOUT_REPLY_MSGID);

  /* Send them all io_select request messages.  */

  if (firstfd == -1)
    {
      if (sigport == MACH_PORT_NULL)
	/* But not if there were no ports to deal with at all.
	   We are just a pure timeout.  */
	portset = __mach_reply_port ();
      else
	portset = sigport;
    }
  else
    {
      portset = MACH_PORT_NULL;

      for (i = firstfd; i <= lastfd; ++i)
	if (!(d[i].type & ~SELECT_ERROR))
	  d[i].reply_port = MACH_PORT_NULL;
	else
	  {
	    int type = d[i].type;
	    d[i].reply_port = __mach_reply_port ();
	    if (timeout == NULL)
	      err = __io_select_request (d[i].io_port, d[i].reply_port, type);
	    else
	      err = __io_select_timeout_request (d[i].io_port, d[i].reply_port,
						 ts, type);
	    if (!err)
	      {
		++asked;
		if (firstfd == lastfd && sigport == MACH_PORT_NULL)
		  /* When there's a single descriptor, we don't need a
		     portset, so just pretend we have one, but really
		     use the single reply port.  */
		  portset = d[i].reply_port;
		else if (got == 0)
		  /* We've got multiple reply ports, so we need a port set to
		     multiplex them.  */
		  {
		    /* We will wait again for a reply later.  */
		    if (portset == MACH_PORT_NULL)
		      /* Create the portset to receive all the replies on.  */
		      err = __mach_port_allocate (__mach_task_self (),
						  MACH_PORT_RIGHT_PORT_SET,
						  &portset);
		    if (! err)
		      /* Put this reply port in the port set.  */
		      __mach_port_move_member (__mach_task_self (),
					       d[i].reply_port, portset);
		  }
	      }
	    else
	      {
		/* No error should happen, but record it for later
		   processing.  */
		d[i].error = err;
		d[i].type |= SELECT_ERROR;
		++got;
	      }
	    _hurd_port_free (&d[i].cell->port, &d[i].ulink, d[i].io_port);
	  }

      if (got == 0 && sigport != MACH_PORT_NULL)
	{
	  if (portset == MACH_PORT_NULL)
	    /* Create the portset to receive the signal message on.  */
	    __mach_port_allocate (__mach_task_self (), MACH_PORT_RIGHT_PORT_SET,
				  &portset);
	  /* Put the signal reply port in the port set.  */
	  __mach_port_move_member (__mach_task_self (), sigport, portset);
	}
    }

  /* GOT is the number of replies (or errors), while READY is the number of
     replies with at least one type bit set.  */
  ready = 0;

  /* Now wait for reply messages.  */
  if (!err && got == 0)
    {
      /* Now wait for io_select_reply messages on PORT,
	 timing out as appropriate.  */

      union
	{
	  mach_msg_header_t head;
#ifdef MACH_MSG_TRAILER_MINIMUM_SIZE
	  struct
	    {
	      mach_msg_header_t head;
	      NDR_record_t ndr;
	      error_t err;
	    } error;
	  struct
	    {
	      mach_msg_header_t head;
	      NDR_record_t ndr;
	      error_t err;
	      int result;
	      mach_msg_trailer_t trailer;
	    } success;
#else
	  struct
	    {
	      mach_msg_header_t head;
	      mach_msg_type_t err_type;
	      error_t err;
	    } error;
	  struct
	    {
	      mach_msg_header_t head;
	      mach_msg_type_t err_type;
	      error_t err;
	      mach_msg_type_t result_type;
	      int result;
	    } success;
#endif
	} msg;
      mach_msg_option_t options;
      error_t msgerr;
      struct timespec from;
      /* Until when those still to answer are waited for, in milliseconds of
	 CLOCK_MONOTONIC; zero until nothing has been found ready.  */
      long long int silent_until = 0;
      int cancel_oldtype;

      /* We rely on servers to implement the timeout, but when there are none,
	 do it on the client side.  */
      if (timeout != NULL && firstfd == -1)
	{
	  /* As a relative time, counted on the clock which is not set.  */
	  int mlsec = reltime_ms (timeout);

	  options = MACH_RCV_TIMEOUT;
	  to = mlsec < 0 ? 0 : mlsec;
	  __clock_gettime (CLOCK_MONOTONIC, &from);
	}
      else
	{
	  options = 0;
	  to = MACH_MSG_TIMEOUT_NONE;
	}

    again:;
      cancel_oldtype = LIBC_CANCEL_ASYNC();
      while ((msgerr = __mach_msg (&msg.head,
				   MACH_RCV_MSG | MACH_RCV_INTERRUPT | options,
				   0, sizeof msg, portset, to,
				   MACH_PORT_NULL)) == MACH_MSG_SUCCESS)
	{
	  LIBC_CANCEL_RESET (cancel_oldtype);

	  /* We got a message.  Decode it.  */
#ifdef MACH_MSG_TYPE_BIT
	  static const mach_msg_type_t inttype = {
	    .msgt_name = MACH_MSG_TYPE_INTEGER_T,
	    .msgt_size = sizeof (integer_t) * 8,
	    .msgt_number = 1,
	    .msgt_inline = TRUE,
	    .msgt_longform = FALSE,
	    .msgt_deallocate = FALSE,
	    .msgt_unused = 0
	  };
#endif

	  if (sigport != MACH_PORT_NULL && sigport == msg.head.msgh_local_port)
	    {
	      /* We actually got interrupted by a signal before
		 __mach_msg; poll for further responses and then
		 return quickly. */
	      err = EINTR;
	      goto poll;
	    }

	  if (msg.head.msgh_id == reply_msgid
	      && msg.head.msgh_size >= sizeof msg.error
	      && !(msg.head.msgh_bits & MACH_MSGH_BITS_COMPLEX)
#ifdef MACH_MSG_TYPE_BIT
	      && !BAD_TYPECHECK (&msg.error.err_type, &inttype)
#endif
	      )
	    {
	      /* This is a properly formatted message so far.
		 See if it is a success or a failure.  */
	      if (msg.error.err == EINTR
		  && msg.head.msgh_size == sizeof msg.error)
		{
		  /* EINTR response; poll for further responses
		     and then return quickly.  */
		  err = EINTR;
		  goto poll;
		}
	      /* Keep in mind msg.success.result can be 0 if a timeout
		 occurred.  */
	      if (msg.error.err
#ifdef MACH_MSG_TYPE_BIT
		  || BAD_TYPECHECK (&msg.success.result_type, &inttype)
#endif
		  || msg.head.msgh_size != sizeof msg.success)
		{
		  /* Error or bogus reply.  */
		  if (!msg.error.err)
		    msg.error.err = EIO;
		  __mach_msg_destroy (&msg.head);
		}

	      /* Look up the respondent's reply port and record its
		 readiness.  */
	      {
		int had = got;
		if (firstfd != -1)
		  for (i = firstfd; i <= lastfd; ++i)
		    if (d[i].type
			&& d[i].reply_port == msg.head.msgh_local_port)
		      {
			if (msg.error.err)
			  {
			    d[i].error = msg.error.err;
			    d[i].type = SELECT_ERROR;
			    ++ready;
			  }
			else
			  {
			    d[i].type &= msg.success.result;
			    if (d[i].type)
			      ++ready;
			  }

			d[i].type |= SELECT_RETURNED;
			++got;
		      }
		assert (got > had);
	      }
	    }

	  if (msg.head.msgh_remote_port != MACH_PORT_NULL)
	    __mach_port_deallocate (__mach_task_self (),
				    msg.head.msgh_remote_port);

	  if (got)
	  poll:
	    {
	      /* Poll for another message.  */
	      to = 0;
	      options |= MACH_RCV_TIMEOUT;
	    }
	}
      LIBC_CANCEL_RESET (cancel_oldtype);

      /* A reply may say that nothing is ready in the time given.  With a
	 short limit, or none left, such a one can come before the reply of a
	 descriptor which is ready.  All that was queued has been taken: wait
	 for the others, but not for long, as one may never answer.  */
      if (msgerr == MACH_RCV_TIMED_OUT && timeout != NULL
	  && !err && !ready && got && got < asked)
	{
	  struct timespec now;
	  long long int now_ms;

	  __clock_gettime (CLOCK_MONOTONIC, &now);
	  now_ms = now.tv_sec * 1000LL + now.tv_nsec / 1000000;
	  if (silent_until == 0)
	    {
	      struct timespec real;
	      long long int rest, short_of = 0;

	      /* What is left of the caller's limit, mostly nothing.  */
	      __clock_gettime (CLOCK_REALTIME, &real);
	      rest = ts.tv_sec - real.tv_sec;
	      if (rest > INT_MAX / 1000 - 1)
		rest = INT_MAX / 1000 - 1;
	      rest = rest * 1000 + (ts.tv_nsec - real.tv_nsec) / 1000000;

	      /* What that limit lacks of the time for an answer: nothing,
		 unless it is a short one.  */
	      if (timeout->tv_sec == 0
		  && timeout->tv_nsec < SELECT_ANSWER_MS * 1000000)
		short_of = SELECT_ANSWER_MS - timeout->tv_nsec / 1000000;
	      silent_until = now_ms + (rest > 0 ? rest : 0) + short_of;
	    }
	  if (silent_until > now_ms)
	    {
	      to = silent_until - now_ms;
	      goto again;
	    }
	}

      if (msgerr == MACH_RCV_TIMED_OUT && !err
	  && timeout != NULL && firstfd == -1)
	{
	  /* Our wait is cut, and the kernel may end it up to a tick early:
	     wait again until there is no time left.  The signal mask and the
	     signal port stay as they are meanwhile.  */
	  int mlsec = reltime_left (&from, timeout, CLOCK_MONOTONIC);

	  if (mlsec >= 0)
	    {
	      to = mlsec;
	      goto again;
	    }
	}

      if (msgerr == MACH_RCV_INTERRUPTED)
	/* Interruption on our side (e.g. signal reception).  */
	err = EINTR;

      if (ready)
	/* At least one descriptor is known to be ready now, so we will
	   return success.  */
	err = 0;
    }

  if (firstfd != -1)
    for (i = firstfd; i <= lastfd; ++i)
      if (d[i].reply_port != MACH_PORT_NULL)
	__mach_port_destroy (__mach_task_self (), d[i].reply_port);

  if (sigport != MACH_PORT_NULL)
    {
      _hurd_sigstate_lock (ss);
      ss->suspended = MACH_PORT_NULL;
      _hurd_sigstate_unlock (ss);
      __mach_port_destroy (__mach_task_self (), sigport);
    }

  if (portset != sigport
      && ((firstfd == -1 && sigport == MACH_PORT_NULL)
	  || ((firstfd != lastfd || sigport != MACH_PORT_NULL)
	      && portset != MACH_PORT_NULL)))
    /* Destroy PORTSET, but only if it's not actually the reply port for a
       single descriptor (in which case it's destroyed in the previous loop;
       not doing it here is just a bit more efficient), nor SIGPORT, which
       is destroyed above.  */
    __mach_port_destroy (__mach_task_self (), portset);

  if (err)
    {
      if (sigmask)
	__sigprocmask (SIG_SETMASK, &oset, NULL);
      return __hurd_fail (err);
    }

  if (pollfds)
    {
      /* Fill in the `revents' members of the user's array, and count those
	 which have any: a bad descriptor is one of them, and it was not
	 counted among the replies.  */
      ready = 0;
      for (i = 0; i < nfds; ++i)
	{
	  int type = d[i].type;
	  int revents = 0;

	  if (type & SELECT_ERROR)
	    switch (d[i].error)
	      {
		case EPIPE:
		  revents = POLLHUP;
		  break;
		case EBADF:
		  revents = POLLNVAL;
		  break;
		default:
		  revents = POLLERR;
		  break;
	      }
	  else
	    if (type & SELECT_RETURNED)
	      {
		if (type & SELECT_READ)
		  revents |= POLLIN;
		if (type & SELECT_WRITE)
		  revents |= POLLOUT;
		if (type & SELECT_URG)
		  revents |= POLLPRI;
	      }

	  pollfds[i].revents = revents;
	  if (revents)
	    ++ready;
	}
    }
  else
    {
      /* Below we recalculate READY to include an increment for each operation
	 allowed on each fd.  */
      ready = 0;

      /* Set the user bitarrays.  We only ever have to clear bits, as all
	 desired ones are initially set.  */
      if (firstfd != -1)
	for (i = firstfd; i <= lastfd; ++i)
	  {
	    int type = d[i].type;

	    if ((type & SELECT_RETURNED) == 0)
	      type = 0;

	    /* Callers of select don't expect to see errors, so we simulate
	       readiness of the erring object and the next call hopefully
	       will get the error again.  */
	    if (type & SELECT_ERROR)
	      {
		type = 0;
		if (readfds != NULL && FD_ISSET (i, readfds))
		  type |= SELECT_READ;
		if (writefds != NULL && FD_ISSET (i, writefds))
		  type |= SELECT_WRITE;
		if (exceptfds != NULL && FD_ISSET (i, exceptfds))
		  type |= SELECT_URG;
	      }

	    if (type & SELECT_READ)
	      ready++;
	    else if (readfds)
	      FD_CLR (i, readfds);
	    if (type & SELECT_WRITE)
	      ready++;
	    else if (writefds)
	      FD_CLR (i, writefds);
	    if (type & SELECT_URG)
	      ready++;
	    else if (exceptfds)
	      FD_CLR (i, exceptfds);
	  }
    }

  if (sigmask && __sigprocmask (SIG_SETMASK, &oset, NULL))
    return -1;

  return ready;
}
