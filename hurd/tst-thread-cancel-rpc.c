/* A thread which waits for the reply of a server must be woken by
   hurd_thread_cancel, and the server told: the threads of a server often
   wait like this for another server.  Other threads must be able to cancel
   while the server has not answered yet.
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

#include <array_length.h>
#include <errno.h>
#include <hurd.h>
#include <hurd/io.h>
#include <hurd/signal.h>
#include <mach.h>
#include <mach/mig_errors.h>
#include <pthread.h>
#include <semaphore.h>
#include <time.h>
#include <unistd.h>
#include <support/check.h>
#include <support/xthread.h>
#include <support/xtime.h>

/* The number of interrupt_operation, from <hurd/interrupt.defs>.  */
#define INTERRUPT_OPERATION 33000

static mach_port_t server_port;
static mach_port_t client_port;
static mach_port_t other_port;
static sem_t asked;
static sem_t answered;
static int interrupts;

static void
reply (mach_msg_header_t *request, kern_return_t code)
{
  mig_reply_header_t answer =
    {
      .Head =
	{
	  .msgh_bits
	    = MACH_MSGH_BITS (MACH_MSGH_BITS_REMOTE (request->msgh_bits), 0),
	  .msgh_size = sizeof answer,
	  .msgh_remote_port = request->msgh_remote_port,
	  .msgh_id = request->msgh_id + 100,
	},
      .RetCodeType =
	{
	  .msgt_name = MACH_MSG_TYPE_INTEGER_32,
	  .msgt_size = 32,
	  .msgt_number = 1,
	  .msgt_inline = TRUE,
	},
      .RetCode = code,
    };
  TEST_COMPARE (mach_msg (&answer.Head, MACH_SEND_MSG, sizeof answer, 0,
			  MACH_PORT_NULL, MACH_MSG_TIMEOUT_NONE,
			  MACH_PORT_NULL), 0);
}

/* A server which answers a read only when it is told to interrupt it.  */
static void *
server (void *arg)
{
  static union
  {
    mach_msg_header_t head;
    char space[1024];
  } request, read;

  while (1)
    {
      TEST_COMPARE (mach_msg (&request.head, MACH_RCV_MSG, 0, sizeof request,
			      server_port, MACH_MSG_TIMEOUT_NONE,
			      MACH_PORT_NULL), 0);
      if (request.head.msgh_id == INTERRUPT_OPERATION)
	{
	  ++interrupts;
	  /* The server can have to cancel one of its own threads before it
	     answers.  */
	  if (other_port != MACH_PORT_NULL)
	    TEST_COMPARE (hurd_thread_cancel (other_port), 0);
	  reply (&request.head, 0);
	  reply (&read.head, EINTR);
	}
      else
	{
	  read = request;
	  TEST_COMPARE (sem_post (&asked), 0);
	}
    }
  return NULL;
}

static void *
client (void *arg)
{
  char buffer[16], *data = buffer;
  mach_msg_type_number_t size = sizeof buffer;

  client_port = mach_thread_self ();
  TEST_COMPARE (io_read (server_port, &data, &size, -1, sizeof buffer), EINTR);
  /* The call has used the request up.  */
  TEST_COMPARE (hurd_check_cancel (), 0);
  TEST_COMPARE (sem_post (&answered), 0);
  return NULL;
}

static void *
other (void *arg)
{
  other_port = mach_thread_self ();
  TEST_COMPARE (sem_post (&asked), 0);
  while (1)
    pause ();
  return NULL;
}

static void
wait_asked (void)
{
  while (sem_wait (&asked) != 0)
    TEST_COMPARE (errno, EINTR);
}

/* Cancel a client which has been waiting for DELAY microseconds.  */
static void
cancel_client (int delay)
{
  int before = interrupts;
  pthread_t thread = xpthread_create (NULL, client, NULL);

  wait_asked ();
  usleep (delay);
  TEST_COMPARE (hurd_thread_cancel (client_port), 0);

  struct timespec limit = xclock_now (CLOCK_REALTIME);
  limit.tv_sec += 10;
  if (sem_timedwait (&answered, &limit) != 0)
    FAIL_EXIT1 ("cancelled after %d us, but still waiting: %m", delay);
  xpthread_join (thread);
  TEST_COMPARE (interrupts, before + 1);
  TEST_COMPARE (mach_port_deallocate (mach_task_self (), client_port), 0);
}

static int
do_test (void)
{
  static const int delays[] = { 0, 100, 1000, 20000, 100000 };

  TEST_COMPARE (sem_init (&asked, 0, 0), 0);
  TEST_COMPARE (sem_init (&answered, 0, 0), 0);
  TEST_COMPARE (mach_port_allocate (mach_task_self (), MACH_PORT_RIGHT_RECEIVE,
				    &server_port), 0);
  TEST_COMPARE (mach_port_insert_right (mach_task_self (), server_port,
					server_port, MACH_MSG_TYPE_MAKE_SEND),
		0);
  xpthread_create (NULL, server, NULL);

  for (int i = 0; i < array_length (delays); ++i)
    cancel_client (delays[i]);

  /* Now the server cancels another thread before it answers.  */
  xpthread_create (NULL, other, NULL);
  wait_asked ();
  for (int i = 0; i < array_length (delays); ++i)
    cancel_client (delays[i]);
  return 0;
}

#define TIMEOUT 60
#include <support/test-driver.c>
