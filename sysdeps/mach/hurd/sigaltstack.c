/* Copyright (C) 1992-2026 Free Software Foundation, Inc.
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
#include <signal.h>
#include <hurd.h>
#include <hurd/signal.h>

/* Run signals handlers on the stack specified by SS (if not NULL).
   If OSS is not NULL, it is filled in with the old signal stack status.  */
int
__sigaltstack (const stack_t *argss, stack_t *oss)
{
  struct hurd_sigstate *s;
  stack_t ss, old;
  int err = 0;

  /* Fault before taking any locks.  */
  if (argss != NULL)
    ss = *argss;
  if (oss != NULL)
    *(volatile stack_t *) oss = *oss;

  s = _hurd_self_sigstate ();
  __spin_lock (&s->lock);

  old = s->sigaltstack;

  if (argss != NULL)
    {
      if (ss.ss_flags & SS_DISABLE)
	{
	  /* With SS_DISABLE, ss_sp and ss_size are ignored, and SS_ONSTACK
	     must not be named along with it.  */
	  if ((ss.ss_flags & ~SS_DISABLE) != 0)
	    err = EINVAL;
	  else if (old.ss_flags & SS_ONSTACK)
	    /* The stack in use cannot be disabled.  */
	    err = EPERM;
	  else
	    {
	      ss.ss_flags = SS_DISABLE;
	      ss.ss_sp = NULL;
	      ss.ss_size = 0;
	      s->sigaltstack = ss;
	    }
	}
      else
	{
	  /* Linux accepts SS_ONSTACK from old programs and clears it:
	     the new stack is not the one in use.  */
	  ss.ss_flags &= ~SS_ONSTACK;
	  if (ss.ss_flags != 0)
	    err = EINVAL;
	  else if (old.ss_flags & SS_ONSTACK)
	    /* The stack in use cannot be changed.  */
	    err = EPERM;
	  else if (ss.ss_size < MINSIGSTKSZ)
	    err = ENOMEM;
	  else
	    s->sigaltstack = ss;
	}
    }

  __spin_unlock (&s->lock);

  if (err != 0)
    return __hurd_fail (err);

  if (oss != NULL)
    *oss = old;

  return 0;
}
libc_hidden_def (__sigaltstack)
weak_alias (__sigaltstack, sigaltstack)
