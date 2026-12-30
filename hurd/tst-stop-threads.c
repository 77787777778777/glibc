/* A process is stopped while its threads wait for servers, and goes on.
   The signal thread takes the replies for all threads while they are
   stopped.  Afterwards each thread must go on with its own call.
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
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <sys/wait.h>
#include <unistd.h>
#include <support/check.h>
#include <support/xthread.h>
#include <support/xunistd.h>

#define THREADS 4
#define ROUNDS 20

static int question[THREADS][2];
static int answer[THREADS][2];

/* Send back each byte that comes.  */
static void *
echo (void *closure)
{
  int i = (intptr_t) closure;

  for (int round = 0; round < ROUNDS; round++)
    {
      char c;

      /* The call may be interrupted when the process is stopped.  */
      if (TEMP_FAILURE_RETRY (read (question[i][0], &c, 1)) != 1)
	FAIL_EXIT1 ("round %d: thread %d cannot read: %m", round, i);
      xwrite (answer[i][1], &c, 1);
    }

  return NULL;
}

static int
do_test (void)
{
  int status;

  for (int i = 0; i < THREADS; i++)
    {
      xpipe (question[i]);
      xpipe (answer[i]);
    }

  pid_t pid = xfork ();
  if (pid == 0)
    {
      pthread_t threads[THREADS];

      for (int i = 0; i < THREADS; i++)
	threads[i] = xpthread_create (NULL, echo, (void *) (intptr_t) i);
      for (int i = 0; i < THREADS; i++)
	xpthread_join (threads[i]);
      _exit (0);
    }

  for (int round = 0; round < ROUNDS; round++)
    {
      /* Let all threads wait in read.  */
      usleep (50000);

      TEST_COMPARE (kill (pid, SIGSTOP), 0);
      TEST_COMPARE (xwaitpid (pid, &status, WUNTRACED), pid);
      if (! WIFSTOPPED (status))
	FAIL_EXIT1 ("round %d: the process has ended with status 0x%x",
		    round, status);
      TEST_COMPARE (kill (pid, SIGCONT), 0);

      for (int i = 0; i < THREADS; i++)
	{
	  char c = round * THREADS + i;

	  xwrite (question[i][1], &c, 1);
	}

      for (int i = 0; i < THREADS; i++)
	{
	  struct pollfd pollfd = { .fd = answer[i][0], .events = POLLIN };
	  char c = -1;

	  if (poll (&pollfd, 1, 5000) != 1)
	    {
	      kill (pid, SIGKILL);
	      FAIL_EXIT1 ("round %d: thread %d does not answer", round, i);
	    }
	  xread (answer[i][0], &c, 1);
	  TEST_COMPARE (c, round * THREADS + i);
	}
    }

  TEST_COMPARE (xwaitpid (pid, &status, 0), pid);
  TEST_COMPARE (status, 0);
  return 0;
}

#include <support/test-driver.c>
