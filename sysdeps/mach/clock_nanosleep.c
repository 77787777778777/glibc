/* clock_nanosleep - high-resolution sleep with specifiable clock.
   Copyright (C) 2002-2026 Free Software Foundation, Inc.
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
#include <mach.h>
#include <time.h>
#include <unistd.h>
#include <posix-timer.h>
#include <reltime-ms.h>
#include <shlib-compat.h>
#include <sysdep-cancel.h>

/* The time left of a sleep of REQ which began at FROM on CLOCK_ID.  With
   FROM zero, REQ is the time of the clock at which the sleep ends.  */
static void
time_left (clockid_t clock_id, const struct timespec *from,
	   const struct timespec *req, struct timespec *left)
{
  struct timespec now, gone;

  __clock_gettime (clock_id, &now);
  timespec_sub (&gone, &now, from);
  timespec_sub (left, req, &gone);
}

static int
nanosleep_call (clockid_t clock_id, const struct timespec *from,
		const struct timespec *req, struct timespec *rem)
{
  mach_port_t recv;
  struct timespec left;
  error_t err;
  int mlsec;

  recv = __mach_reply_port ();

  time_left (clock_id, from, req, &left);
  mlsec = reltime_ms (&left);

  /* The wait is cut, and the kernel may end it up to a tick early: wait
     again until there is no time left.  A sleep of no time still calls
     mach_msg, where it can be cancelled.  */
  do
    {
      int cancel_oldtype = LIBC_CANCEL_ASYNC();
      err = __mach_msg (NULL, MACH_RCV_MSG|MACH_RCV_TIMEOUT|MACH_RCV_INTERRUPT,
			0, 0, recv, mlsec < 0 ? 0 : mlsec, MACH_PORT_NULL);
      LIBC_CANCEL_RESET (cancel_oldtype);

      if (err != EMACH_RCV_TIMED_OUT)
	break;

      time_left (clock_id, from, req, &left);
      mlsec = reltime_ms (&left);
    }
  while (mlsec >= 0);

  __mach_port_destroy (mach_task_self (), recv);

  if (err == EMACH_RCV_INTERRUPTED)
    {
      if (rem != NULL)
	{
	  time_left (clock_id, from, req, &left);
	  if (left.tv_sec < 0)
	    left.tv_sec = left.tv_nsec = 0;
	  *rem = left;
	}

      return EINTR;
    }

  return 0;
}

int
__clock_nanosleep (clockid_t clock_id, int flags, const struct timespec *req,
		   struct timespec *rem)
{
  if ((clock_id != CLOCK_REALTIME && clock_id != CLOCK_MONOTONIC
       && clock_id != CLOCK_MONOTONIC_RAW
       && clock_id != CLOCK_REALTIME_COARSE
       && clock_id != CLOCK_MONOTONIC_COARSE)
      || req->tv_sec < 0
      || !valid_nanoseconds (req->tv_nsec)
      || (flags != 0 && flags != TIMER_ABSTIME))
    return EINVAL;

  struct timespec from = { 0, 0 };

  if (flags == TIMER_ABSTIME)
    /* Make sure we are not modifying the struct pointed to by REM.  */
    rem = NULL;
  else
    {
      /* A relative sleep is not to be moved by setting the clock.  */
      clock_id = CLOCK_MONOTONIC;
      if (__clock_gettime (clock_id, &from) != 0)
	return errno;
    }

  return nanosleep_call (clock_id, &from, req, rem);
}
libc_hidden_def (__clock_nanosleep)
versioned_symbol (libc, __clock_nanosleep, clock_nanosleep, GLIBC_2_17);
/* clock_nanosleep moved to libc in version 2.17;
   old binaries may expect the symbol version it had in librt.  */
#if SHLIB_COMPAT (libc, GLIBC_2_2, GLIBC_2_17)
strong_alias (__clock_nanosleep, __clock_nanosleep_2);
compat_symbol (libc, __clock_nanosleep_2, clock_nanosleep, GLIBC_2_2);
#endif
