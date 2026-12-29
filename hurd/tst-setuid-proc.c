/* Calls to the proc server while another thread changes the user.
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

/* seteuid gives the process a new port to the proc server and the old one is
   destroyed.  What other threads do in that moment must not fail because of
   it.  Each case runs in a process of its own, as it may never end.  */

#include <errno.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define SECONDS 2
#define EXITS 500
#define STOPS 400

static volatile int stop;
static long changes;
static volatile int changer_done;

/* To an absolute time: on Linux seteuid signals every thread, and a sleep
   which is started again with what remains may never end.  */
static void
pause_us (long us)
{
  struct timespec t;

  clock_gettime (CLOCK_REALTIME, &t);
  t.tv_nsec += us % 1000000 * 1000;
  t.tv_sec += us / 1000000 + t.tv_nsec / 1000000000;
  t.tv_nsec %= 1000000000;
  while (clock_nanosleep (CLOCK_REALTIME, TIMER_ABSTIME, &t, NULL) == EINTR)
    ;
}

static void *
change_user (void *arg)
{
  while (!stop)
    {
      if (seteuid (geteuid ()) != 0)
	{
	  printf ("seteuid: %s\n", strerror (errno));
	  return arg;
	}
      changes++;
    }
  changer_done = 1;
  return NULL;
}

static void
start_changer (void)
{
  pthread_t changer;

  if (pthread_create (&changer, NULL, change_user, NULL) != 0)
    _exit (1);
}

static pid_t
start_child (void (*what) (int), int arg)
{
  pid_t pid;

  fflush (stdout);
  pid = fork ();
  if (pid == 0)
    {
      what (arg);
      _exit (1);
    }
  if (pid < 0)
    {
      perror ("fork");
      _exit (1);
    }
  return pid;
}

static void
wait_forever (int arg)
{
  while (1)
    pause ();
}

static void
end_now (int arg)
{
  _exit (0);
}

/* Several calls, each in a thread of its own.  */

/* Two children: one stays, the other has ended and is not waited for, so its
   number still belongs to it.  */
static pid_t living, ended;

static int
call_waitpid (void)
{
  return waitpid (living, NULL, WNOHANG) != 0;
}

/* With 0, the Hurd answers from what it has.  */
static int
call_getpgid (void)
{
  return getpgid (getpid ()) == -1;
}

static int
call_getsid (void)
{
  return getsid (0) == -1;
}

static int
call_kill (void)
{
  return kill (getpid (), 0) != 0;
}

static int
call_sigkill (void)
{
  return kill (ended, SIGKILL) != 0;
}

static struct caller
{
  const char *name;
  int (*call) (void);
  long calls, failed;
  int error;
  volatile int done;
} callers[] =
  {
    { "waitpid", call_waitpid },
    { "getpgid", call_getpgid },
    { "getsid", call_getsid },
    { "kill (0)", call_kill },
    { "kill (SIGKILL)", call_sigkill },
  };

#define CALLERS (sizeof callers / sizeof callers[0])

static void *
run (void *arg)
{
  struct caller *c = arg;

  while (!stop)
    {
      if (c->call () && c->failed++ == 0)
	c->error = errno;
      c->calls++;
    }
  c->done = 1;
  return NULL;
}

static void
calls (int arg)
{
  pthread_t thread;
  int status = 0;

  living = start_child (wait_forever, 0);
  ended = start_child (end_now, 0);
  pause_us (200000);
  start_changer ();
  for (size_t i = 0; i < CALLERS; i++)
    if (pthread_create (&thread, NULL, run, &callers[i]) != 0)
      _exit (1);
  pause_us (SECONDS * 1000000);
  stop = 1;

  /* A call which never returns must not keep the others from being
     reported.  */
  for (int i = 0; i < 100; i++)
    {
      size_t n = changer_done;
      for (size_t k = 0; k < CALLERS; k++)
	n += callers[k].done;
      if (n == CALLERS + 1)
	break;
      pause_us (100000);
    }

  printf ("%ld changes of user\n", changes);
  if (changes == 0)
    status = 1;
  for (size_t i = 0; i < CALLERS; i++)
    {
      if (!callers[i].done)
	{
	  printf ("%s: a call does not return\n", callers[i].name);
	  status = 1;
	  continue;
	}
      printf ("%s: %ld calls, %ld failed%s%s\n", callers[i].name,
	      callers[i].calls, callers[i].failed,
	      callers[i].failed ? ", first: " : "",
	      callers[i].failed ? strerror (callers[i].error) : "");
      if (callers[i].failed || callers[i].calls == 0)
	status = 1;
    }
  fflush (stdout);
  _exit (status);
}

/* The status given to _exit.  */

static void
exit_soon (int us)
{
  start_changer ();
  pause_us (us);
  _exit (7);
}

static void
statuses (int arg)
{
  int lost = 0, other = 0, status;

  for (int i = 0; i < EXITS; i++)
    {
      pid_t pid = start_child (exit_soon, 1000 + i * 10);

      if (waitpid (pid, &status, 0) != pid)
	status = -1;
      if (!WIFEXITED (status) || WEXITSTATUS (status) != 7)
	{
	  if (lost++ == 0)
	    other = status;
	}
    }
  printf ("_exit: %d of %d statuses lost", lost, EXITS);
  if (lost)
    printf (", first: %#x", other);
  puts ("");
  fflush (stdout);
  _exit (lost != 0);
}

/* A process which is stopped and goes on again.  */

static void
only_change (int arg)
{
  start_changer ();
  wait_forever (0);
}

static void
stops (int arg)
{
  pid_t pid = start_child (only_change, 0);
  int status, i;

  pause_us (20000);
  for (i = 0; i < STOPS; i++)
    {
      if (kill (pid, SIGSTOP) != 0
	  || waitpid (pid, &status, WUNTRACED) != pid || !WIFSTOPPED (status)
	  || kill (pid, SIGCONT) != 0)
	break;
      pause_us (i * 7 % 1000);
    }
  if (i < STOPS)
    printf ("stop: failed after %d times: %s, status %#x\n", i,
	    strerror (errno), status);
  else
    printf ("stop: %d times\n", i);
  kill (pid, SIGKILL);
  waitpid (pid, &status, 0);
  fflush (stdout);
  _exit (i < STOPS);
}

/* Run WHAT for at most a minute.  */
static int
run_case (const char *name, void (*what) (int))
{
  int status, passed;
  pid_t pid;

  fflush (stdout);
  pid = fork ();
  if (pid == 0)
    {
      setpgid (0, 0);
      alarm (60);
      what (0);
    }
  if (waitpid (pid, &status, 0) != pid)
    status = -1;
  kill (-pid, SIGKILL);
  passed = WIFEXITED (status) && WEXITSTATUS (status) == 0;
  printf ("%s: %s", passed ? "PASS" : "FAIL", name);
  if (!passed && WIFSIGNALED (status))
    printf (": %s", WTERMSIG (status) == SIGALRM
	    ? "did not end" : strsignal (WTERMSIG (status)));
  puts ("");
  return !passed;
}

static int
do_test (void)
{
  int status = 0;

  status |= run_case ("calls", calls);
  status |= run_case ("exit statuses", statuses);
  status |= run_case ("stop and continue", stops);
  return status;
}

#define TIMEOUT 200
#include <support/test-driver.c>
