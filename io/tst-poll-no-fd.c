/* Test poll and ppoll when there is no descriptor to wait for.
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
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include <support/check.h>
#include <support/timespec.h>
#include <support/xsignal.h>
#include <support/xtime.h>
#include <support/xunistd.h>

/* A list of descriptors has one letter for each: 'n' a negative one, which
   is passed over, 'c' a closed one, 'i' the read end of an empty pipe, 'r'
   of a pipe with a byte in it, 'z' of an empty one with no events asked.  A
   time limit of -1 is none; a call which is to end only by a signal gets
   SIGALRM after a second.  */
static const struct row
{
  const char *list;
  int with_mask;
  int limit_ms;
  /* -1 for a call which a signal interrupts.  */
  int ready;
} rows[] =
  {
    { "n", 0, 200, 0 },
    { "nn", 0, 200, 0 },
    { "ni", 0, 200, 0 },
    { "z", 0, 200, 0 },
    { "zn", 0, 200, 0 },
    { "nc", 0, -1, 1 },
    { "nr", 0, -1, 1 },
    { "n", 0, -1, -1 },
    { "", 1, 200, 0 },
    { "n", 1, 200, 0 },
    { "z", 1, 200, 0 },
    { "n", 1, -1, -1 },
    { "c", 1, -1, 1 },
    { "cc", 1, 60 * 1000, 2 },
    { "nc", 1, -1, 1 },
  };

/* Less than the 200 ms of the rows which wait, for coarse clocks.  */
#define AT_LEAST_NS (150 * 1000 * 1000)

#define MOST 2

static void
handler (int signum)
{
}

static void
run_row (const struct row *row)
{
  struct pollfd fds[MOST];
  int count = strlen (row->list);

  for (int i = 0; i < count; i++)
    if (row->list[i] != '\0' && strchr ("irz", row->list[i]) != NULL)
      {
	int ends[2];
	xpipe (ends);
	if (row->list[i] == 'r')
	  xwrite (ends[1], "x", 1);
	fds[i].fd = ends[0];
      }
  for (int i = 0; i < count; i++)
    {
      if (row->list[i] == 'n')
	fds[i].fd = -1;
      if (row->list[i] == 'c')
	fds[i].fd = xdup (STDOUT_FILENO);
    }
  for (int i = 0; i < count; i++)
    {
      if (row->list[i] == 'c')
	xclose (fds[i].fd);
      fds[i].events = row->list[i] == 'z' ? 0 : POLLIN;
      fds[i].revents = -1;
    }

  sigset_t mask;
  sigemptyset (&mask);
  sigaddset (&mask, SIGUSR1);
  struct timespec limit =
    {
      .tv_sec = row->limit_ms / 1000,
      .tv_nsec = row->limit_ms % 1000 * 1000000L,
    };

  if (row->ready == -1)
    {
      struct sigaction act = { .sa_handler = handler };
      xsigaction (SIGALRM, &act, NULL);
      alarm (1);
    }

  struct timespec start = xclock_now (CLOCK_MONOTONIC);
  errno = 0;
  int ready;
  if (row->with_mask)
    ready = ppoll (fds, count, row->limit_ms < 0 ? NULL : &limit, &mask);
  else
    ready = poll (fds, count, row->limit_ms);

  TEST_COMPARE (ready, row->ready);
  if (row->ready == -1)
    TEST_COMPARE (errno, EINTR);
  else
    for (int i = 0; i < count; i++)
      TEST_COMPARE (fds[i].revents,
		    row->list[i] == 'c' ? POLLNVAL
		    : row->list[i] == 'r' ? POLLIN : 0);
  if (row->ready == 0)
    TEST_TIMESPEC_NOW_OR_AFTER (CLOCK_MONOTONIC,
				timespec_add (start, make_timespec
					      (0, AT_LEAST_NS)));
}

static int
do_test (void)
{
  for (size_t i = 0; i < sizeof rows / sizeof rows[0]; i++)
    {
      char name[64];
      snprintf (name, sizeof name, "\"%s\", %s, %d ms", rows[i].list,
		rows[i].with_mask ? "ppoll with a mask" : "poll",
		rows[i].limit_ms);

      /* A child for each, so that one which does not return stops alone.  */
      pid_t child = xfork ();
      if (child == 0)
	{
	  /* The watchdog; a row which a signal is to end sets its own.  */
	  alarm (5);
	  run_row (&rows[i]);
	  _exit (0);
	}

      int status;
      xwaitpid (child, &status, 0);
      if (WIFSIGNALED (status))
	{
	  printf ("%s: did not return\n", name);
	  FAIL ("%s", name);
	}
      else if (status != 0)
	{
	  printf ("%s: failed\n", name);
	  FAIL ("%s", name);
	}
    }

  return 0;
}

/* A row which stands takes 5 s.  */
#define TIMEOUT 100
#include <support/test-driver.c>
