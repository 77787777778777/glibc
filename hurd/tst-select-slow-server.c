/* Test poll and select with a short time limit, or none left, beside a
   server which answers later than another one, or never.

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
#include <limits.h>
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

#include <support/check.h>
#include <support/xsignal.h>
#include <support/xthread.h>
#include <support/xtime.h>
#include <support/xunistd.h>

/* The message numbers of io_select and io_select_timeout.  */
enum { select_id = 21012, select_timeout_id = 21031 };

/* Serve the port *ARG: answer every io_select and io_select_timeout with
   "ready to be read", 50 ms after it arrives.  */
static void *
server (void *arg)
{
  mach_port_t port = *(mach_port_t *) arg;

  for (;;)
    {
      struct
      {
        mach_msg_header_t head;
        char body[128];
      } request;
      mach_msg_type_name_t type;

      TEST_COMPARE (mach_msg (&request.head, MACH_RCV_MSG, 0, sizeof request,
                              port, MACH_MSG_TIMEOUT_NONE, MACH_PORT_NULL),
                    MACH_MSG_SUCCESS);
      type = MACH_MSGH_BITS_REMOTE (request.head.msgh_bits);
      usleep (50000);
      /* The caller may have gone on without the answer: errors are of no
         interest.  */
      if (request.head.msgh_id == select_id)
        io_select_reply (request.head.msgh_remote_port, type, 0, SELECT_READ);
      else if (request.head.msgh_id == select_timeout_id)
        io_select_timeout_reply (request.head.msgh_remote_port, type, 0,
                                 SELECT_READ);
      else
        FAIL_EXIT1 ("unexpected message %d", (int) request.head.msgh_id);
    }
  return NULL;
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

/* Throw away what has queued up in PORT, which nothing else receives from:
   the requests of calls which did not wait for an answer.  */
static void
drain (mach_port_t port)
{
  struct
  {
    mach_msg_header_t head;
    char body[128];
  } request;

  while (mach_msg (&request.head, MACH_RCV_MSG | MACH_RCV_TIMEOUT, 0,
                   sizeof request, port, 0, MACH_PORT_NULL)
         == MACH_MSG_SUCCESS)
    mach_msg_destroy (&request.head);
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

/* SILENT is served by nobody, through PORT.  OTHER is a pipe, with a byte in
   it when READY is one.  A call returns for a ready descriptor at once, and
   otherwise when its limit of MS has passed, or not long after.  */
static void
check_silent (int silent, mach_port_t port, int other, int silent_first,
              int ready, int ms)
{
  struct pollfd fds[2];
  int s = silent_first ? 0 : 1;
  long long int least = LLONG_MAX;

  fds[s].fd = silent;
  fds[!s].fd = other;
  fds[0].events = fds[1].events = POLLIN;

  /* The quickest of a few calls, as any one of them may be held up.  */
  for (int i = 0; i < 3; i++)
    {
      struct timespec start = xclock_now (CLOCK_MONOTONIC);
      int got = poll (fds, 2, ms);
      long long int took = since_ms (start);

      printf ("silent server %s, beside %s pipe, limit %d ms: %d after "
              "%lld ms\n",
              silent_first ? "first" : "second",
              ready ? "a ready" : "an empty", ms, got, took);
      TEST_COMPARE (got, ready);
      TEST_COMPARE (fds[s].revents, 0);
      TEST_COMPARE (fds[!s].revents, ready ? POLLIN : 0);
      if (!ready)
        {
          /* Coarse clocks.  */
          TEST_VERIFY (took >= ms - 50);
          TEST_VERIFY (took < ms + 500);
        }
      if (took < least)
        least = took;
      drain (port);
    }
  if (ready)
    /* Less than the 100 ms for which a silent server may be waited for.  */
    TEST_VERIFY (least < 90);
  else
    /* A server which never answers costs nothing beyond the limit once the
       limit is as long as the time given for an answer, 100 ms.  */
    TEST_VERIFY (least < (ms < 100 ? 100 : ms) + 80);
}

/* A signal which arrives while the call waits for SILENT ends it with EINTR:
   the call never returns zero after the handler has run.  */
static void
check_signal (int silent, mach_port_t port, int other, int ms, int after_ms,
              int with_mask)
{
  struct pollfd fds[2];
  struct itimerval timer = { .it_value = { 0, after_ms * 1000 } };
  struct itimerval off = { { 0, 0 }, { 0, 0 } };
  struct timespec limit = { 0, ms * 1000000L };
  sigset_t block, mask;

  fds[0].fd = silent;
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
  drain (port);
}

static int
do_test (void)
{
  static mach_port_t port;
  struct pollfd one;
  int late, idle[2];

  TEST_COMPARE (mach_port_allocate (mach_task_self (),
                                    MACH_PORT_RIGHT_RECEIVE, &port),
                KERN_SUCCESS);
  TEST_COMPARE (mach_port_insert_right (mach_task_self (), port, port,
                                        MACH_MSG_TYPE_MAKE_SEND),
                KERN_SUCCESS);
  /* SIGALRM is for this thread only: the server inherits it blocked.  */
  sigset_t alarm_set;
  sigemptyset (&alarm_set);
  sigaddset (&alarm_set, SIGALRM);
  xpthread_sigmask (SIG_BLOCK, &alarm_set, NULL);
  xpthread_create (NULL, server, &port);
  xpthread_sigmask (SIG_UNBLOCK, &alarm_set, NULL);

  /* O_NOCTTY: openport would else ask the port whether it is a terminal.  */
  late = openport (port, O_RDONLY | O_NOCTTY);
  TEST_VERIFY_EXIT (late >= 0);
  xpipe (idle);

  /* A server which never answers: nothing receives from its port.  */
  static mach_port_t silent_port;
  int silent, full[2], empty[2];

  TEST_COMPARE (mach_port_allocate (mach_task_self (),
                                    MACH_PORT_RIGHT_RECEIVE, &silent_port),
                KERN_SUCCESS);
  TEST_COMPARE (mach_port_insert_right (mach_task_self (), silent_port,
                                        silent_port, MACH_MSG_TYPE_MAKE_SEND),
                KERN_SUCCESS);
  silent = openport (silent_port, O_RDONLY | O_NOCTTY);
  TEST_VERIFY_EXIT (silent >= 0);
  xpipe (full);
  xwrite (full[1], "x", 1);
  xpipe (empty);
  struct sigaction act = { .sa_handler = handler };
  xsigaction (SIGALRM, &act, NULL);

  for (int silent_first = 0; silent_first < 2; silent_first++)
    for (int ms = 0; ms <= 200; ms += 200)
      {
        check_silent (silent, silent_port, empty[0], silent_first, 0, ms);
        check_silent (silent, silent_port, full[0], silent_first, 1, ms);
      }

  check_signal (silent, silent_port, empty[0], 0, 50, 0);
  check_signal (silent, silent_port, empty[0], 30, 60, 0);
  check_signal (silent, silent_port, empty[0], 0, 50, 1);
  check_signal (silent, silent_port, empty[0], 30, 60, 1);

  /* Alone, its answer is waited for.  */
  one.fd = late;
  one.events = POLLIN;
  TEST_COMPARE (poll (&one, 1, 0), 1);

  /* Beside a descriptor whose server says at once that nothing is ready.  */
  for (int late_first = 0; late_first < 2; late_first++)
    {
      check (late, idle[0], late_first, 0);
      check (late, idle[0], late_first, 10);
    }

  return 0;
}

#include <support/test-driver.c>
