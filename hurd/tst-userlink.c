/* Users of port cells which leave their frame without _hurd_port_free.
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

#include <hurd.h>
#include <hurd/port.h>
#include <mach.h>
#include <pthread.h>
#include <setjmp.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include <support/check.h>
#include <support/xsignal.h>
#include <support/xthread.h>

#define DEPTH 40

/* A port cell of our own, holding the one send right of a new port.  */
struct cell
{
  struct hurd_port port;
  mach_port_t name;
};

static void
cell_init (struct cell *c)
{
  c->name = mach_reply_port ();
  TEST_VERIFY_EXIT (MACH_PORT_VALID (c->name));
  TEST_COMPARE (mach_port_insert_right (mach_task_self (), c->name, c->name,
					MACH_MSG_TYPE_MAKE_SEND), 0);
  _hurd_port_init (&c->port, c->name);
}

/* How many send references remain on the port of C: one until it has left the
   cell and its last user is gone.  */
static int
send_refs (const struct cell *c)
{
  mach_port_urefs_t refs = 0;
  TEST_COMPARE (mach_port_get_refs (mach_task_self (), c->name,
				    MACH_PORT_RIGHT_SEND, &refs), 0);
  return refs;
}

/* The cell of C is to lose all its users and then have REFS send references.
   The sigstate of a cancelled thread is destroyed after the thread has exited
   for pthread_join, so give that time.  */
static void
check_settled (struct cell *c, int refs)
{
  for (int i = 0; i < 500; ++i)
    {
      if (atomic_load ((struct hurd_userlink *_Atomic *) &c->port.users) == NULL
	  && send_refs (c) == refs)
	break;
      usleep (10000);
    }
  TEST_VERIFY (c->port.users == NULL);
  TEST_COMPARE (send_refs (c), refs);
}

/* A thread which stays inside HURD_PORT_USE, DEPTH times over, until it is
   cancelled or released.  */
struct user
{
  struct cell *cell;
  int depth;
  pthread_barrier_t inside;
  atomic_bool release;
  pthread_t thread;
};

static void
use_port (struct user *u, int depth)
{
  HURD_PORT_USE (&u->cell->port,
		 ({
		   TEST_COMPARE (port, u->cell->name);
		   if (depth > 1)
		     use_port (u, depth - 1);
		   else
		     {
		       xpthread_barrier_wait (&u->inside);
		       while (!atomic_load (&u->release))
			 {
			   pthread_testcancel ();
			   usleep (1000);
			 }
		     }
		   0;
		 }));
}

static void *
user_thread (void *arg)
{
  struct user *u = arg;
  use_port (u, u->depth);
  return NULL;
}

static void
user_start (struct user *u, struct cell *c, int depth)
{
  u->cell = c;
  u->depth = depth;
  atomic_store (&u->release, false);
  xpthread_barrier_init (&u->inside, NULL, 2);
  u->thread = xpthread_create (NULL, user_thread, u);
  xpthread_barrier_wait (&u->inside);
}

static void
user_cancel (struct user *u)
{
  xpthread_cancel (u->thread);
  TEST_VERIFY (xpthread_join (u->thread) == PTHREAD_CANCELED);
  xpthread_barrier_destroy (&u->inside);
}

static void
user_release (struct user *u)
{
  atomic_store (&u->release, true);
  TEST_VERIFY (xpthread_join (u->thread) == NULL);
  xpthread_barrier_destroy (&u->inside);
}

/* One user, cancelled.  With DETACH its port leaves the cell first.  */
static void
test_cancel (bool detach, int depth)
{
  printf ("info: cancel, depth %d%s\n", depth, detach ? ", detached" : "");
  static struct cell c;
  static struct user u;
  cell_init (&c);
  user_start (&u, &c, depth);
  if (detach)
    _hurd_port_set (&c.port, MACH_PORT_NULL);
  TEST_COMPARE (send_refs (&c), 1);
  user_cancel (&u);
  check_settled (&c, detach ? 0 : 1);
}

/* Two users, of which the first or the second is cancelled while the other
   goes on.  */
static void
test_two (bool detach, int cancelled)
{
  printf ("info: two users, cancel %d%s\n", cancelled,
	  detach ? ", detached" : "");
  static struct cell c[4];
  static struct user users[4][2];
  static int next;
  struct cell *cell = &c[next];
  struct user *u = users[next];
  ++next;

  cell_init (cell);
  user_start (&u[0], cell, 1);
  user_start (&u[1], cell, 1);
  if (detach)
    _hurd_port_set (&cell->port, MACH_PORT_NULL);
  user_cancel (&u[cancelled]);
  TEST_COMPARE (send_refs (cell), 1);
  user_release (&u[1 - cancelled]);
  check_settled (cell, detach ? 0 : 1);
}

static sigjmp_buf env;

static void
jump (int sig)
{
  siglongjmp (env, 1);
}

enum how { by_longjmp, by_handler };

static void
use_and_jump (struct cell *c, bool detach, enum how how, int depth)
{
  HURD_PORT_USE (&c->port,
		 ({
		   TEST_VERIFY (MACH_PORT_VALID (port));
		   if (depth > 1)
		     use_and_jump (c, detach, how, depth - 1);
		   else
		     {
		       if (detach)
			 _hurd_port_set (&c->port, MACH_PORT_NULL);
		       if (how == by_longjmp)
			 siglongjmp (env, 1);
		       else
			 raise (SIGUSR1);
		     }
		   0;
		 }));
  FAIL_EXIT1 ("returned from a frame which was to be unwound");
}

/* The same thread leaves its frames by a non-local exit.  */
static void
test_jump (bool detach, enum how how, int depth)
{
  printf ("info: jump %d, depth %d%s\n", (int) how, depth,
	  detach ? ", detached" : "");
  static struct cell c[16];
  static int next;
  struct cell *cell = &c[next++];
  cell_init (cell);

  struct sigaction sa = { .sa_handler = jump };
  xsigaction (SIGUSR1, &sa, NULL);

  if (sigsetjmp (env, 1) == 0)
    use_and_jump (cell, detach, how, depth);

  TEST_VERIFY (cell->port.users == NULL);
  TEST_COMPARE (send_refs (cell), detach ? 0 : 1);
}

static int
do_test (void)
{
  for (int detach = 0; detach <= 1; ++detach)
    {
      test_cancel (detach, 1);
      test_cancel (detach, DEPTH);
      test_two (detach, 0);
      test_two (detach, 1);
      for (enum how how = by_longjmp; how <= by_handler; ++how)
	{
	  test_jump (detach, how, 1);
	  test_jump (detach, how, DEPTH);
	}
    }
  return 0;
}

#include <support/test-driver.c>
