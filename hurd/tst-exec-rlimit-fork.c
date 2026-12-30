/* A forked child gets a free lock of the resource limits.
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

/* fork stops the other threads while it copies the task.  A thread can hold
   _hurd_rlimit_lock at that moment, and it is not there in the child to
   release it again.  A child which asks for a limit, or which starts a
   program, then waits for ever.

   A thread here asks for a limit in a loop without a pause, while the main
   thread forks and starts this program again, which ends at once.  Each
   child has a time limit: one which waits for the lock ends with SIGALRM.  */

#include <signal.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>

#include <support/check.h>
#include <support/xthread.h>
#include <support/xunistd.h>

extern char **environ;

/* How many children the main thread starts, and how long it gives each.  */
enum { rounds = 200, seconds = 10 };

static atomic_bool stop;

/* Ask for a limit without a pause, until the main thread says stop.  */
static void *
ask_for_limits (void *arg)
{
  while (!atomic_load (&stop))
    {
      struct rlimit rl;

      if (getrlimit (RLIMIT_NOFILE, &rl) != 0)
	FAIL_EXIT1 ("getrlimit (RLIMIT_NOFILE): %m");
    }
  return NULL;
}

int
main (int argc, char **argv)
{
  pthread_t thread;
  unsigned int round;
  unsigned int how_many = rounds;

  /* The program which the children start ends at once.  */
  if (argc > 1 && strcmp (argv[1], "quick") == 0)
    return 0;

  if (argc > 1)
    how_many = strtoul (argv[1], NULL, 10);

  thread = xpthread_create (NULL, ask_for_limits, NULL);

  for (round = 1; round <= how_many; round++)
    {
      pid_t pid = xfork ();
      int status;

      if (pid == 0)
	{
	  char *quick[] = { argv[0], (char *) "quick", NULL };

	  /* A child which waits for the lock is ended by this.  */
	  alarm (seconds);
	  execve (argv[0], quick, environ);
	  fprintf (stderr, "execve: %m\n");
	  _exit (127);
	}

      xwaitpid (pid, &status, 0);

      if (! WIFEXITED (status) || WEXITSTATUS (status) != 0)
	{
	  atomic_store (&stop, true);
	  if (WIFSIGNALED (status))
	    printf ("round %u: the child ended with signal %d\n", round,
		    WTERMSIG (status));
	  FAIL_EXIT1 ("round %u: the child ended with status %#x",
		      round, status);
	}
    }

  atomic_store (&stop, true);
  xpthread_join (thread);
  printf ("%u children started the program and ended\n", how_many);
  return 0;
}
