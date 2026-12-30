/* A process which gets a fatal signal must end soon, even if its threads
   wait for the reply of a server which never answers, or of this process
   itself.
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
#include <mach/mig_errors.h>
#include <pthread.h>
#include <semaphore.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <sys/param.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include <support/check.h>
#include <support/xthread.h>
#include <support/xtime.h>
#include <support/xunistd.h>

/* The number of interrupt_operation, from <hurd/interrupt.defs>.  */
#define INTERRUPT_OPERATION 33000

/* A message with this number ends the server.  */
#define THE_END 1

/* No process may take longer than this many seconds to end.  */
#define LIMIT 10

enum { max_threads = 10 };

/* What a server does with the calls of the process that dies.  */
enum answer
  {
    never,			/* It answers interrupt_operation only.  */
    late,			/* It needs some time after that.  */
    itself			/* The process is its own server.  */
  };

static enum answer answer;
static mach_port_t server_port;
static sem_t asked;
static bool finished;

static void
reply (mach_msg_header_t *request, kern_return_t code)
{
  mig_reply_header_t message =
    {
      .Head =
	{
	  .msgh_bits
	    = MACH_MSGH_BITS (MACH_MSGH_BITS_REMOTE (request->msgh_bits), 0),
	  .msgh_size = sizeof message,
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
  TEST_COMPARE (mach_msg (&message.Head, MACH_SEND_MSG, sizeof message, 0,
			  MACH_PORT_NULL, MACH_MSG_TIMEOUT_NONE,
			  MACH_PORT_NULL), 0);
}

static void *
server (void *arg)
{
  static union
  {
    mach_msg_header_t head;
    char space[1024];
  } request, call;

  while (1)
    {
      TEST_COMPARE (mach_msg (&request.head, MACH_RCV_MSG, 0, sizeof request,
			      server_port, MACH_MSG_TIMEOUT_NONE,
			      MACH_PORT_NULL), 0);
      if (request.head.msgh_id == THE_END)
	return NULL;
      if (request.head.msgh_id != INTERRUPT_OPERATION)
	{
	  call = request;
	  TEST_COMPARE (sem_post (&asked), 0);
	  continue;
	}

      reply (&request.head, 0);
      if (answer == late)
	{
	  usleep (100000);
	  __atomic_store_n (&finished, true, __ATOMIC_SEQ_CST);
	  reply (&call.head, EINTR);
	}
    }
}

static void
end_server (pthread_t thread)
{
  mach_msg_header_t message =
    {
      .msgh_bits = MACH_MSGH_BITS (MACH_MSG_TYPE_MAKE_SEND, 0),
      .msgh_size = sizeof message,
      .msgh_remote_port = server_port,
      .msgh_id = THE_END,
    };

  TEST_COMPARE (mach_msg (&message, MACH_SEND_MSG, sizeof message, 0,
			  MACH_PORT_NULL, MACH_MSG_TIMEOUT_NONE,
			  MACH_PORT_NULL), 0);
  xpthread_join (thread);
}

static void *
client (void *arg)
{
  char buffer[16], *data = buffer;
  mach_msg_type_number_t size = sizeof buffer;

  io_read (server_port, &data, &size, -1, sizeof buffer);
  FAIL_EXIT1 ("a call has returned");
  return NULL;
}

/* Start THREADS threads which wait for the server, and never return.  */
static void
child (int threads)
{
  mach_port_status_t status;

  for (int i = 0; i < threads; i++)
    xpthread_create (NULL, client, NULL);

  if (answer == itself)
    {
      /* All other threads wait for this process when it ends.  */
      do
	{
	  usleep (10000);
	  TEST_COMPARE (mach_port_get_receive_status (mach_task_self (),
						      server_port,
						      &status), 0);
	}
      while (status.mps_msgcount < MIN (threads, status.mps_qlimit));
      raise (SIGTERM);
      FAIL_EXIT1 ("SIGTERM did not end the process");
    }

  while (1)
    pause ();
}

static void
test (const char *what, enum answer how, int threads)
{
  struct timespec start, now;
  mach_msg_type_name_t type;
  pthread_t thread;
  mach_port_t port;
  double seconds;
  int status;
  pid_t pid;

  answer = how;
  finished = false;
  TEST_COMPARE (sem_init (&asked, 0, 0), 0);
  TEST_COMPARE (mach_port_allocate (mach_task_self (), MACH_PORT_RIGHT_RECEIVE,
				    &server_port), 0);
  TEST_COMPARE (mach_port_insert_right (mach_task_self (), server_port,
					server_port, MACH_MSG_TYPE_MAKE_SEND),
		0);

  /* The child has a port of its own under the same name.  */
  pid = xfork ();
  if (pid == 0)
    child (threads);

  xclock_gettime (CLOCK_MONOTONIC, &start);
  if (how != itself)
    {
      /* Become the server of the child's port.  */
      task_t task = pid2task (pid);

      TEST_VERIFY_EXIT (task != MACH_PORT_NULL);
      TEST_COMPARE (mach_port_extract_right (task, server_port,
					     MACH_MSG_TYPE_MOVE_RECEIVE,
					     &port, &type), 0);
      TEST_COMPARE (mach_port_deallocate (mach_task_self (), task), 0);
      TEST_COMPARE (mach_port_destroy (mach_task_self (), server_port), 0);
      server_port = port;
      thread = xpthread_create (NULL, server, NULL);
      for (int i = 0; i < threads; i++)
	TEST_COMPARE (TEMP_FAILURE_RETRY (sem_wait (&asked)), 0);

      xclock_gettime (CLOCK_MONOTONIC, &start);
      TEST_COMPARE (kill (pid, SIGTERM), 0);
    }

  while (1)
    {
      pid_t ended = waitpid (pid, &status, WNOHANG);

      TEST_VERIFY_EXIT (ended == 0 || ended == pid);
      xclock_gettime (CLOCK_MONOTONIC, &now);
      seconds = (now.tv_sec - start.tv_sec
		 + (now.tv_nsec - start.tv_nsec) / 1e9);
      if (ended == pid)
	{
	  printf ("%s: ended after %.1f seconds\n", what, seconds);
	  break;
	}
      if (seconds > LIMIT)
	{
	  printf ("%s: still there after %.1f seconds\n", what, seconds);
	  support_record_failure ();
	  TEST_COMPARE (kill (pid, SIGKILL), 0);
	  xwaitpid (pid, &status, 0);
	  break;
	}
      usleep (20000);
    }

  if (seconds <= LIMIT)
    {
      TEST_VERIFY (WIFSIGNALED (status));
      TEST_COMPARE (WTERMSIG (status), SIGTERM);
      /* The process waits for a server which needs some time.  */
      if (how == late)
	TEST_VERIFY (__atomic_load_n (&finished, __ATOMIC_SEQ_CST));
    }

  if (how != itself)
    end_server (thread);
  TEST_COMPARE (mach_port_destroy (mach_task_self (), server_port), 0);
}

static int
do_test (void)
{
  test ("the server needs some time", late, 1);
  test ("the server never answers", never, 3);
  test ("the process is its own server", itself, max_threads);
  return 0;
}

#define TIMEOUT 60
#include <support/test-driver.c>
