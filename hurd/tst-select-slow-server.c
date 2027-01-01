/* Test poll and select with a short time limit, or none left, beside a
   server which answers later than another one, or never, or which says that it
   was interrupted.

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
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <sys/select.h>
#include <sys/time.h>
#include <unistd.h>

#include <hurd.h>
#include <hurd/hurd_types.h>
#include <hurd/io_reply.h>
#include <mach.h>
#include <mach/mig_errors.h>

#include <support/check.h>
#include <support/support.h>
#include <support/xsignal.h>
#include <support/xthread.h>
#include <support/xtime.h>
#include <support/xunistd.h>

/* The message numbers of io_select and io_select_timeout.  */
enum { select_id = 21012, select_timeout_id = 21031 };

struct request
{
  mach_msg_header_t head;
  char body[128];
};

/* Receive one io_select or io_select_timeout from PORT.  */
static void
get_request (mach_port_t port, struct request *request)
{
  TEST_COMPARE (mach_msg (&request->head, MACH_RCV_MSG, 0, sizeof *request,
                          port, MACH_MSG_TIMEOUT_NONE, MACH_PORT_NULL),
                MACH_MSG_SUCCESS);
}

/* Answer REQUEST with RESULT.  The caller may have gone on without the
   answer: errors are of no interest.  */
static void
send_result (struct request *request, int result)
{
  mach_msg_type_name_t type = MACH_MSGH_BITS_REMOTE (request->head.msgh_bits);

  if (request->head.msgh_id == select_id)
    io_select_reply (request->head.msgh_remote_port, type, 0, result);
  else if (request->head.msgh_id == select_timeout_id)
    io_select_timeout_reply (request->head.msgh_remote_port, type, 0, result);
  else
    FAIL_EXIT1 ("unexpected message %d", (int) request->head.msgh_id);
}

/* Answer REQUEST with EINTR, as a server does when the call was interrupted,
   or when its port has no senders any more.  */
static void
send_eintr (struct request *request)
{
  mach_msg_type_name_t type = MACH_MSGH_BITS_REMOTE (request->head.msgh_bits);
  mig_reply_header_t reply =
    {
      .Head = { .msgh_bits = MACH_MSGH_BITS (type, 0),
                .msgh_size = sizeof reply,
                .msgh_remote_port = request->head.msgh_remote_port,
                .msgh_id = request->head.msgh_id + 100 },
      .RetCodeType = { .msgt_name = MACH_MSG_TYPE_INTEGER_32,
                       .msgt_size = 32, .msgt_number = 1,
                       .msgt_inline = TRUE },
      .RetCode = EINTR
    };

  TEST_COMPARE (mach_msg (&reply.Head, MACH_SEND_MSG, sizeof reply, 0,
                          MACH_PORT_NULL, MACH_MSG_TIMEOUT_NONE,
                          MACH_PORT_NULL), MACH_MSG_SUCCESS);
}

/* Receive one request from PORT, and answer it with RESULT after MS.  */
static void
answer (mach_port_t port, int result, int ms)
{
  struct request request;

  get_request (port, &request);
  usleep (ms * 1000);
  send_result (&request, result);
}

/* Serve the port *ARG: whatever is asked, it is ready to be read, and that
   is said after 50 ms.  */
static void *
server (void *arg)
{
  for (;;)
    answer (*(mach_port_t *) arg, SELECT_READ, 50);
  return NULL;
}

/* Say once from the port *ARG that nothing is ready.  */
static void *
idle_server (void *arg)
{
  answer (*(mach_port_t *) arg, 0, 50);
  return NULL;
}

static mach_port_t
new_port (void)
{
  mach_port_t port;

  TEST_COMPARE (mach_port_allocate (mach_task_self (),
                                    MACH_PORT_RIGHT_RECEIVE, &port),
                KERN_SUCCESS);
  TEST_COMPARE (mach_port_insert_right (mach_task_self (), port, port,
                                        MACH_MSG_TYPE_MAKE_SEND),
                KERN_SUCCESS);
  return port;
}

/* A new descriptor whose server is whoever receives from PORT.  */
static int
new_fd (mach_port_t port)
{
  TEST_COMPARE (mach_port_mod_refs (mach_task_self (), port,
                                    MACH_PORT_RIGHT_SEND, 1), KERN_SUCCESS);
  /* O_NOCTTY: openport would else ask the port whether it is a terminal.  */
  int fd = openport (port, O_RDONLY | O_NOCTTY);
  TEST_VERIFY_EXIT (fd >= 0);
  return fd;
}

/* LATE is served by server, IDLE is a pipe with nothing in it.  Both are ready
   or not at the time of the call, so only LATE may be reported.  */
static void
check (int late, int idle, int late_first, int ms)
{
  struct pollfd fds[2];
  int l = late_first ? 0 : 1;
  struct timeval tv = { 0, ms * 1000 };
  fd_set set;

  fds[l].fd = late;
  fds[!l].fd = idle;
  fds[0].events = fds[1].events = POLLIN;
  TEST_COMPARE (poll (fds, 2, ms), 1);
  TEST_COMPARE (fds[l].revents, POLLIN);
  TEST_COMPARE (fds[!l].revents, 0);

  FD_ZERO (&set);
  FD_SET (late, &set);
  FD_SET (idle, &set);
  TEST_COMPARE (select ((late > idle ? late : idle) + 1, &set, NULL, NULL,
                        &tv), 1);
  TEST_VERIFY (FD_ISSET (late, &set));
  TEST_VERIFY (!FD_ISSET (idle, &set));
}

/* How many requests wait in PORT for being received.  */
static int
queued (mach_port_t port)
{
  struct mach_port_status status;

  TEST_COMPARE (mach_port_get_receive_status (mach_task_self (), port,
                                              &status), KERN_SUCCESS);
  return status.mps_msgcount;
}

static long long int
since_ms (struct timespec start)
{
  struct timespec now = xclock_now (CLOCK_MONOTONIC);

  return ((now.tv_sec - start.tv_sec) * 1000LL
          + (now.tv_nsec - start.tv_nsec) / 1000000);
}

static volatile sig_atomic_t signals;

static void
handler (int signum)
{
  ++signals;
}

/* How long the C library waits for a server which does not respond, and what
   a call may take longer on a busy machine.  That has to be less, or it would
   not show whether the call has waited for such a server.  */
enum { answer_ms = 5000, slack_ms = 4000 };

/* Call poll TIMES times with a limit of MS for SILENT, whose server PORT
   answers nothing, and OTHER, a pipe with a byte in it when READY is one.  A
   call returns for a ready descriptor at once, and otherwise when its limit
   has passed.  Only the first one may wait for SILENT when FIRST is one.
   More calls than a queue has room for must return: one request is all that
   the server gets.  */
static void
check_silent (int silent, mach_port_t port, int other, int ready, int ms,
              int times, int first)
{
  for (int i = 0; i < times; i++)
    {
      struct pollfd fds[2] = { { silent, POLLIN }, { other, POLLIN } };
      struct timespec start = xclock_now (CLOCK_MONOTONIC);
      int got = poll (fds, 2, ms);
      long long int took = since_ms (start);

      printf ("silent server beside %s pipe, limit %d ms: %d after %lld ms\n",
              ready ? "a ready" : "an empty", ms, got, took);
      TEST_COMPARE (got, ready);
      TEST_COMPARE (fds[0].revents, 0);
      TEST_COMPARE (fds[1].revents, ready ? POLLIN : 0);
      /* Coarse clocks, and a busy machine.  */
      if (!ready)
        TEST_VERIFY (took >= ms - 50);
      if (first && i == 0)
        TEST_VERIFY (took < ms + answer_ms + slack_ms);
      else
        TEST_VERIFY (took < (ready ? 0 : ms) + slack_ms);
      TEST_COMPARE (queued (port), 1);
    }
}

/* FD is ready to be read, as its server says after a while, and OTHER is an
   empty pipe.  */
static void
check_ready (const char *what, int fd, int other, int ms)
{
  struct pollfd fds[2] = { { fd, POLLIN }, { other, POLLIN } };
  struct timespec start = xclock_now (CLOCK_MONOTONIC);
  int got = poll (fds, 2, ms);
  long long int took = since_ms (start);

  printf ("%s, limit %d ms: %d after %lld ms\n", what, ms, got, took);
  TEST_COMPARE (got, 1);
  TEST_VERIFY (took < slack_ms);
  TEST_COMPARE (fds[0].revents, POLLIN);
  TEST_COMPARE (fds[1].revents, 0);
}

/* Leave a request to PORT unanswered through a new descriptor: the call
   returns for FULL, a pipe with a byte in it.  */
static int
unanswered (mach_port_t port, int full)
{
  int fd = new_fd (port);

  check_silent (fd, port, full, 1, 0, 1, 0);
  return fd;
}

/* What the thread below does to FD, whose server receives from PORT and owes
   an answer: it makes it a duplicate of TO, or closes it when TO is -1.  */
struct change
{
  mach_port_t port;
  int fd;
  int to;
};

/* While another thread waits for the answer which is owed, change the
   descriptor, and then answer.  */
static void *
change (void *arg)
{
  struct change *c = arg;

  usleep (200 * 1000);
  if (c->to == -1)
    xclose (c->fd);
  else
    TEST_COMPARE (dup2 (c->to, c->fd), c->fd);
  answer (c->port, SELECT_READ, 0);
  return NULL;
}

/* Two servers, and the thread which calls them.  */
struct two
{
  mach_port_t interrupted;
  mach_port_t ready;
  int ready_first;
  thread_t caller;
};

/* One server says EINTR and the other one that there is something to read.
   The caller is stopped meanwhile, so that it finds both answers.  */
static void *
answer_both (void *arg)
{
  struct two *t = arg;
  struct request interrupted, ready;

  get_request (t->interrupted, &interrupted);
  get_request (t->ready, &ready);
  TEST_COMPARE (thread_suspend (t->caller), KERN_SUCCESS);
  if (t->ready_first)
    send_result (&ready, SELECT_READ);
  send_eintr (&interrupted);
  if (!t->ready_first)
    send_result (&ready, SELECT_READ);
  TEST_COMPARE (thread_resume (t->caller), KERN_SUCCESS);
  return NULL;
}

/* A descriptor whose server was interrupted is not ready, also when the call
   succeeds because another one is.  */
static void
check_interrupted (int ready_first, int ms)
{
  struct two t = { .interrupted = new_port (), .ready = new_port (),
                   .ready_first = ready_first, .caller = mach_thread_self () };
  struct pollfd fds[2] = { { new_fd (t.interrupted), POLLIN },
                           { new_fd (t.ready), POLLIN } };
  struct timeval tv = { ms / 1000, 0 };
  fd_set set;
  pthread_t thr;

  thr = xpthread_create (NULL, answer_both, &t);
  TEST_COMPARE (poll (fds, 2, ms), 1);
  TEST_COMPARE (fds[0].revents, 0);
  TEST_COMPARE (fds[1].revents, POLLIN);
  xpthread_join (thr);

  FD_ZERO (&set);
  FD_SET (fds[0].fd, &set);
  FD_SET (fds[1].fd, &set);
  thr = xpthread_create (NULL, answer_both, &t);
  TEST_COMPARE (select (fds[1].fd + 1, &set, NULL, NULL,
                        ms < 0 ? NULL : &tv), 1);
  TEST_VERIFY (!FD_ISSET (fds[0].fd, &set));
  TEST_VERIFY (FD_ISSET (fds[1].fd, &set));
  xpthread_join (thr);
  printf ("an interrupted server beside a ready one, %s, limit %d ms\n",
          ready_first ? "ready first" : "interrupted first", ms);

  xclose (fds[0].fd);
  xclose (fds[1].fd);
  mach_port_deallocate (mach_task_self (), t.caller);
  mach_port_destroy (mach_task_self (), t.interrupted);
  mach_port_destroy (mach_task_self (), t.ready);
}

/* A signal which arrives while the call waits for a server ends it with EINTR:
   the call never returns zero after the handler has run.  */
static void
check_signal (int other, int ms, int after_ms, int with_mask)
{
  struct pollfd fds[2];
  struct itimerval timer = { .it_value = { 0, after_ms * 1000 } };
  struct itimerval off = { { 0, 0 }, { 0, 0 } };
  struct timespec limit = { 0, ms * 1000000L };
  sigset_t block, mask;

  fds[0].fd = new_fd (new_port ());
  fds[1].fd = other;
  fds[0].events = fds[1].events = POLLIN;

  sigemptyset (&block);
  sigaddset (&block, SIGALRM);
  if (with_mask)
    xpthread_sigmask (SIG_BLOCK, &block, &mask);

  signals = 0;
  TEST_COMPARE (setitimer (ITIMER_REAL, &timer, NULL), 0);
  errno = 0;
  struct timespec start = xclock_now (CLOCK_MONOTONIC);
  int got = with_mask ? ppoll (fds, 2, &limit, &mask) : poll (fds, 2, ms);
  int error = errno;
  int caught = signals;
  long long int took = since_ms (start);
  TEST_COMPARE (setitimer (ITIMER_REAL, &off, NULL), 0);

  printf ("signal after %d ms, limit %d ms, %s: %d%s after %lld ms\n",
          after_ms, ms, with_mask ? "ppoll" : "poll", got,
          got == -1 && error == EINTR ? " EINTR" : "", took);
  if (got == -1)
    TEST_COMPARE (error, EINTR);
  else
    {
      TEST_COMPARE (got, 0);
      TEST_COMPARE (caught, 0);
    }

  if (with_mask)
    xpthread_sigmask (SIG_SETMASK, &mask, NULL);
  xclose (fds[0].fd);
}

static int
do_test (void)
{
  static mach_port_t port, silent_port, stale_port;
  int late, silent, fd, idle[2], full[2];

  port = new_port ();
  /* SIGALRM is for this thread only: the server inherits it blocked.  */
  sigset_t alarm_set;
  sigemptyset (&alarm_set);
  sigaddset (&alarm_set, SIGALRM);
  xpthread_sigmask (SIG_BLOCK, &alarm_set, NULL);
  xpthread_create (NULL, server, &port);
  xpthread_sigmask (SIG_UNBLOCK, &alarm_set, NULL);
  struct sigaction act = { .sa_handler = handler };
  xsigaction (SIGALRM, &act, NULL);

  late = new_fd (port);
  xpipe (idle);
  xpipe (full);
  xwrite (full[1], "x", 1);

  /* Beside a descriptor whose server says at once that nothing is ready.  */
  for (int late_first = 0; late_first < 2; late_first++)
    {
      check (late, idle[0], late_first, 0);
      check (late, idle[0], late_first, 10);
    }
  /* Alone.  */
  check_ready ("late server alone", late, -1, 0);

  /* A server which does not respond.  */
  silent_port = new_port ();
  silent = new_fd (silent_port);
  check_silent (silent, silent_port, full[0], 1, 0, 8, 0);
  check_silent (silent, silent_port, idle[0], 0, 0, 8, 1);
  check_silent (silent, silent_port, idle[0], 0, 200, 8, 0);
  check_silent (silent, silent_port, full[0], 1, 200, 8, 0);
  check_silent (silent, silent_port, full[0], 1, -1, 8, 0);
  check_silent (silent, silent_port, -1, 0, 0, 8, 0);

  /* The child has a server of its own behind the descriptor, which owes it
     nothing.  */
  pid_t pid = xfork ();
  if (pid == 0)
    {
      xpthread_create (NULL, server, &silent_port);
      check_ready ("child", silent, idle[0], 0);
      _exit (support_record_failure_is_failed ());
    }
  int status;
  xwaitpid (pid, &status, 0);
  TEST_COMPARE (status, 0);

  /* Then it responds: a call which waits already finds out, and so do the
     next ones.  */
  xpthread_sigmask (SIG_BLOCK, &alarm_set, NULL);
  xpthread_create (NULL, server, &silent_port);
  check_ready ("server is back", silent, idle[0], -1);
  check_ready ("server is back", silent, idle[0], 0);

  /* An answer which came after its call is not the answer to the next.  */
  stale_port = new_port ();
  fd = unanswered (stale_port, full[0]);
  answer (stale_port, SELECT_READ, 0);
  pthread_t thr = xpthread_create (NULL, idle_server, &stale_port);
  struct pollfd fds[2] = { { fd, POLLIN }, { idle[0], POLLIN } };
  TEST_COMPARE (poll (fds, 2, 0), 0);
  xpthread_join (thr);
  xclose (fd);

  /* The descriptor changes during a call which waits for such an answer and
     has no limit: it goes on with the new server.  */
  struct change c = { .port = new_port (), .to = late };
  c.fd = unanswered (c.port, full[0]);
  thr = xpthread_create (NULL, change, &c);
  check_ready ("dup2 during the call", c.fd, idle[0], -1);
  xpthread_join (thr);
  xclose (c.fd);
  /* Or there is none any more.  */
  c.port = new_port ();
  c.to = -1;
  c.fd = fds[0].fd = unanswered (c.port, full[0]);
  thr = xpthread_create (NULL, change, &c);
  TEST_COMPARE (poll (fds, 2, -1), 1);
  TEST_COMPARE (fds[0].revents, POLLNVAL);
  TEST_COMPARE (fds[1].revents, 0);
  xpthread_join (thr);
  xpthread_sigmask (SIG_UNBLOCK, &alarm_set, NULL);

  /* What the old server owes says nothing about a new one.  */
  fd = unanswered (new_port (), full[0]);
  TEST_COMPARE (dup2 (late, fd), fd);
  check_ready ("after dup2", fd, idle[0], 0);
  xclose (fd);
  fd = unanswered (new_port (), full[0]);
  xclose (fd);
  TEST_COMPARE (new_fd (port), fd);
  check_ready ("after close", fd, idle[0], 0);

  for (int ready_first = 0; ready_first < 2; ready_first++)
    {
      check_interrupted (ready_first, -1);
      check_interrupted (ready_first, 20000);
    }

  check_signal (idle[0], 0, 50, 0);
  check_signal (idle[0], 30, 60, 0);
  check_signal (idle[0], 0, 50, 1);
  check_signal (idle[0], 30, 60, 1);

  return 0;
}

#define TIMEOUT 100
#include <support/test-driver.c>
