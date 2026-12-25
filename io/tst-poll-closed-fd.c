/* Test poll and ppoll with closed descriptors in the list.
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

#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include <support/check.h>
#include <support/xunistd.h>

/* A list of descriptors has one letter for each: 'i' the read end of an empty
   pipe, 'r' of a pipe with a byte in it, 'c' a closed descriptor, 'C' one
   with no events asked.  A closed one is an event, so every call here returns
   at once.  */
static const struct row
{
  const char *list;
  int ready;
} rows[] =
  {
    { "cii", 1 }, { "ici", 1 }, { "iic", 1 }, { "cic", 2 }, { "cci", 2 },
    { "cr", 2 }, { "rc", 2 }, { "c", 1 }, { "cc", 2 },
    /* POLLNVAL whatever the events.  */
    { "C", 1 }, { "iC", 1 }, { "Ci", 1 }, { "cC", 2 },
  };

enum how { POLL_NO_LIMIT, POLL_LIMIT, PPOLL_NO_LIMIT, PPOLL_LIMIT, HOWS };

static const char *const how_names[HOWS] =
  {
    "poll, no time limit", "poll, 60 s", "ppoll with a mask, no time limit",
    "ppoll with a mask, 60 s",
  };

#define MOST 3

static void
run_row (const struct row *row, enum how how)
{
  struct pollfd fds[MOST];
  int pipes[MOST][2];
  int count = strlen (row->list);
  int closed[MOST];

  for (int i = 0; i < count; i++)
    closed[i] = row->list[i] == 'c' || row->list[i] == 'C';

  for (int i = 0; i < count; i++)
    if (!closed[i])
      {
	xpipe (pipes[i]);
	if (row->list[i] == 'r')
	  xwrite (pipes[i][1], "x", 1);
	fds[i].fd = pipes[i][0];
      }
  /* The closed ones last, so that no pipe takes their numbers.  */
  for (int i = 0; i < count; i++)
    if (closed[i])
      fds[i].fd = xdup (STDOUT_FILENO);
  for (int i = 0; i < count; i++)
    {
      if (closed[i])
	xclose (fds[i].fd);
      fds[i].events = row->list[i] == 'C' ? 0 : POLLIN;
      fds[i].revents = -1;
    }

  sigset_t mask;
  sigemptyset (&mask);
  sigaddset (&mask, SIGUSR1);
  struct timespec limit = { .tv_sec = 60 };

  int ready;
  switch (how)
    {
    case POLL_NO_LIMIT:
      ready = poll (fds, count, -1);
      break;
    case POLL_LIMIT:
      ready = poll (fds, count, 60 * 1000);
      break;
    case PPOLL_NO_LIMIT:
      ready = ppoll (fds, count, NULL, &mask);
      break;
    default:
      ready = ppoll (fds, count, &limit, &mask);
      break;
    }

  TEST_COMPARE (ready, row->ready);
  for (int i = 0; i < count; i++)
    TEST_COMPARE (fds[i].revents,
		  closed[i] ? POLLNVAL
		  : row->list[i] == 'r' ? POLLIN : 0);
}

static int
do_test (void)
{
  for (size_t i = 0; i < sizeof rows / sizeof rows[0]; i++)
    for (enum how how = 0; how < HOWS; how++)
      {
	/* A child for each, so that one which does not return stops alone.  */
	pid_t child = xfork ();
	if (child == 0)
	  {
	    alarm (5);
	    run_row (&rows[i], how);
	    _exit (0);
	  }

	int status;
	xwaitpid (child, &status, 0);
	if (WIFSIGNALED (status))
	  FAIL ("\"%s\", %s: did not return", rows[i].list, how_names[how]);
	else
	  TEST_COMPARE (status, 0);
      }

  return 0;
}

/* A row which stands takes 5 s, and there are many.  */
#define TIMEOUT 200
#include <support/test-driver.c>
