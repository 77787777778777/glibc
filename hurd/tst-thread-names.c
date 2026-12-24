/* A thread which has ended leaves no dead port name behind.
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

#include <mach.h>
#include <pthread.h>
#include <semaphore.h>
#include <stdio.h>
#include <unistd.h>

#include <support/check.h>
#include <support/xthread.h>

/* THREADS threads of each kind.  SLACK allows for what the library keeps for
   itself.  All port names are counted and printed, only the dead ones are
   checked: a cancelled thread also leaves a name which is not dead.  */
enum { threads = 100, slack = 4 };

/* Count the port names of the task, and into DEAD the dead ones.  */
static unsigned int
port_names (unsigned int *dead)
{
  mach_port_name_array_t names;
  mach_port_type_array_t types;
  mach_msg_type_number_t n, ntypes;

  TEST_COMPARE (mach_port_names (mach_task_self (), &names, &n,
				 &types, &ntypes), 0);
  *dead = 0;
  for (mach_msg_type_number_t i = 0; i < ntypes; ++i)
    if (types[i] & MACH_PORT_TYPE_DEAD_NAME)
      ++*dead;
  vm_deallocate (mach_task_self (), (vm_address_t) names, n * sizeof *names);
  vm_deallocate (mach_task_self (), (vm_address_t) types,
		 ntypes * sizeof *types);
  return n;
}

static void *
returns_at_once (void *arg)
{
  return NULL;
}

/* usleep receives on the thread's reply port.  */
static void *
returns_after_a_call (void *arg)
{
  usleep (100);
  return NULL;
}

static void *
waits_to_be_cancelled (void *arg)
{
  while (1)
    pause ();
  return NULL;
}

static sem_t done;

static void *
posts (void *arg)
{
  usleep (100);
  TEST_COMPARE (sem_post (&done), 0);
  return NULL;
}

static void
joined (void *(*body) (void *), int n)
{
  for (int i = 0; i < n; ++i)
    xpthread_join (xpthread_create (NULL, body, NULL));
}

static void
at_once (int n)
{
  joined (returns_at_once, n);
}

static void
after_a_call (int n)
{
  joined (returns_after_a_call, n);
}

static void
cancelled (int n)
{
  for (int i = 0; i < n; ++i)
    {
      pthread_t t = xpthread_create (NULL, waits_to_be_cancelled, NULL);
      /* Both before the thread is in pause and while it is in it.  */
      if (i % 2)
	usleep (1000);
      xpthread_cancel (t);
      TEST_VERIFY (xpthread_join (t) == PTHREAD_CANCELED);
    }
}

static void
detached (int n)
{
  pthread_attr_t attr;
  xpthread_attr_init (&attr);
  xpthread_attr_setdetachstate (&attr, PTHREAD_CREATE_DETACHED);
  for (int i = 0; i < n; ++i)
    xpthread_create (&attr, posts, NULL);
  for (int i = 0; i < n; ++i)
    TEST_COMPARE (sem_wait (&done), 0);
  xpthread_attr_destroy (&attr);
}

static void
check (const char *kind, void (*run) (int))
{
  unsigned int before, after, dead_before, dead_after;

  run (5);
  usleep (200000);
  before = port_names (&dead_before);
  run (threads);
  /* A thread is still on its way out when it has been joined: its names are
     dead only when it has gone.  */
  usleep (200000);
  for (int i = 0; i < 200; ++i)
    {
      after = port_names (&dead_after);
      if (dead_after <= dead_before + slack)
	break;
      usleep (10000);
    }
  printf ("info: %s: %u -> %u names, %u -> %u dead, over %d threads\n", kind,
	  before, after, dead_before, dead_after, threads);
  TEST_VERIFY (dead_after <= dead_before + slack);
}

static int
do_test (void)
{
  TEST_COMPARE (sem_init (&done, 0, 0), 0);
  check ("returned at once", at_once);
  check ("returned after a call", after_a_call);
  check ("cancelled", cancelled);
  check ("detached", detached);
  return 0;
}

#define TIMEOUT 60
#include <support/test-driver.c>
