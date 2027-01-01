/* A signal must reach a thread which waits for the reply of a server, even
   if the server does not take messages any more and its queue is full.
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
#include <hurd.h>
#include <hurd/io.h>
#include <mach.h>
#include <pthread.h>
#include <semaphore.h>
#include <signal.h>
#include <stdio.h>
#include <sys/mman.h>
#include <unistd.h>
#include <support/check.h>
#include <support/xsignal.h>
#include <support/xthread.h>
#include <support/xtime.h>

enum { rounds = 5 };

static mach_port_t server_port;
static sem_t handled;
static sem_t answered;

static void
handler (int signo)
{
  sem_post (&handled);
}

static void *
client (void *arg)
{
  char buffer[16], *data = buffer;
  mach_msg_type_number_t size = sizeof buffer;

  /* Nobody ever answers this.  */
  TEST_VERIFY (io_read (server_port, &data, &size, -1, sizeof buffer) != 0);
  TEST_COMPARE (sem_post (&answered), 0);
  return NULL;
}

static mach_port_msgcount_t
messages (void)
{
  mach_port_status_t status;

  TEST_COMPARE (mach_port_get_receive_status (mach_task_self (), server_port,
					      &status), 0);
  return status.mps_msgcount;
}

/* Send messages to the server until its queue is full.  */
static void
fill_queue (void)
{
  mach_msg_return_t err;

  do
    {
      mach_msg_header_t message =
	{
	  .msgh_bits = MACH_MSGH_BITS (MACH_MSG_TYPE_COPY_SEND, 0),
	  .msgh_size = sizeof message,
	  .msgh_remote_port = server_port,
	};
      err = mach_msg (&message, MACH_SEND_MSG | MACH_SEND_TIMEOUT,
		      sizeof message, 0, MACH_PORT_NULL, 0, MACH_PORT_NULL);
      if (err == MACH_SEND_TIMED_OUT)
	/* The kernel has given the right in the message back.  */
	TEST_COMPARE (mach_port_deallocate (mach_task_self (),
					    message.msgh_remote_port), 0);
    }
  while (err == 0);
  TEST_COMPARE (err, MACH_SEND_TIMED_OUT);
}

static mach_port_urefs_t
send_rights (void)
{
  mach_port_urefs_t refs;

  TEST_COMPARE (mach_port_get_refs (mach_task_self (), server_port,
				    MACH_PORT_RIGHT_SEND, &refs), 0);
  return refs;
}

/* Return how many names of ports this process has.  */
static int
count_ports (void)
{
  mach_port_array_t names = NULL;
  mach_port_type_array_t types = NULL;
  mach_msg_type_number_t nnames = 0, ntypes = 0;

  TEST_COMPARE (mach_port_names (mach_task_self (), &names, &nnames,
				 &types, &ntypes), 0);
  munmap (names, nnames * sizeof *names);
  munmap (types, ntypes * sizeof *types);
  return nnames;
}

static void
wait_for (sem_t *sem, const char *what)
{
  struct timespec limit = xclock_now (CLOCK_REALTIME);

  limit.tv_sec += 10;
  while (sem_timedwait (sem, &limit) != 0)
    if (errno != EINTR)
      FAIL_EXIT1 ("%s: %m", what);
}

static int
do_test (void)
{
  int first = 0, last = 0;

  TEST_COMPARE (sem_init (&handled, 0, 0), 0);
  TEST_COMPARE (sem_init (&answered, 0, 0), 0);
  xsignal (SIGUSR1, handler);

  for (int round = 1; round <= rounds; round++)
    {
      TEST_COMPARE (mach_port_allocate (mach_task_self (),
					MACH_PORT_RIGHT_RECEIVE,
					&server_port), 0);
      TEST_COMPARE (mach_port_insert_right (mach_task_self (), server_port,
					    server_port,
					    MACH_MSG_TYPE_MAKE_SEND), 0);
      pthread_t thread = xpthread_create (NULL, client, NULL);
      while (messages () == 0)
	usleep (1000);
      fill_queue ();
      TEST_COMPARE (send_rights (), 1);

      xpthread_kill (thread, SIGUSR1);
      wait_for (&handled, "the signal is not handled");
      wait_for (&answered, "the thread still waits for the reply");
      xpthread_join (thread);

      TEST_COMPARE (send_rights (), 1);
      TEST_COMPARE (mach_port_destroy (mach_task_self (), server_port), 0);
      last = count_ports ();
      if (round == 1)
	first = last;
    }

  /* A right that is left over in each round would show here.  */
  printf ("names of ports: %d after the first round, %d after the last\n",
	  first, last);
  TEST_VERIFY (last < first + rounds - 1);
  return 0;
}

#define TIMEOUT 60
#include <support/test-driver.c>
