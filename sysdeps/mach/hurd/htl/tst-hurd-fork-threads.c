/* Test that the child of a fork can use the thread library again.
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

#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <gnu/lib-names.h>
#include <pthread.h>
#include <resolv.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include <array_length.h>
#include <support/check.h>
#include <support/support.h>
#include <support/temp_file.h>
#include <support/xdlfcn.h>
#include <support/xthread.h>
#include <support/xtime.h>
#include <support/xunistd.h>

#define THREADS 3
#define FORKS 200
#define PATIENCE 5		/* Seconds which a child gets.  */

static pthread_t main_thread;

static void *
nothing (void *arg)
{
  return arg;
}

/* What the other threads do all the time, and what the child does.  */

static void
new_thread (void)
{
  xpthread_join (xpthread_create (NULL, nothing, NULL));
}

static void
new_key (void)
{
  pthread_key_t key;
  TEST_VERIFY_EXIT (pthread_key_create (&key, NULL) == 0);
  TEST_VERIFY_EXIT (pthread_key_delete (key) == 0);
}

static void
look_up (void)
{
  TEST_VERIFY_EXIT (dlsym (RTLD_DEFAULT, "malloc") != NULL);
}

static void
load (void)
{
  /* Only for a global library, dlclose waits until nobody looks up symbols.  */
  xdlclose (xdlopen (LIBM_SO, RTLD_NOW | RTLD_GLOBAL));
}

static void
try_join (void)
{
  TEST_VERIFY_EXIT (pthread_tryjoin_np (main_thread, NULL) == EBUSY);
}

static void *
outlive (void *arg)
{
  xpthread_join (main_thread);
  _exit (0);
}

static void
end_first (void)
{
  xpthread_create (NULL, outlive, NULL);
  pthread_exit (NULL);
}

static volatile sig_atomic_t signal_arrived;

static void
note_signal (int sig)
{
  signal_arrived = 1;
}

/* What the other threads do all the time: take a signal.  */
static void
take_signals (void)
{
  raise (SIGUSR1);
}

/* The signal thread of the parent may have been inside a critical section
   when we were forked.  A signal must still reach this child.  */
static void
receive_signal (void)
{
  signal_arrived = 0;
  if (raise (SIGUSR1) != 0)
    _exit (1);
  for (int i = 0; i < 2000 && !signal_arrived; i++)
    usleep (1000);
  _exit (!signal_arrived);
}

static const struct
{
  const char *name;
  void (*others) (void);
  void (*child) (void);
} cases[] =
  {
    { "new threads", new_thread, new_thread },
    { "new keys", new_key, new_key },
    { "a library, while others look up symbols", look_up, load },
    { "the end of the thread which others wait for", try_join, end_first },
    { "signals, while other threads take signals", take_signals,
      receive_signal },
  };

static void *
again (void *use)
{
  while (1)
    ((void (*) (void)) use) ();
  return NULL;
}

/* Return whether the process PID ends without an error.  */
static bool
ends (pid_t pid)
{
  struct timespec start, now;
  int status;

  xclock_gettime (CLOCK_MONOTONIC, &start);
  do
    {
      pid_t ret = xwaitpid (pid, &status, WNOHANG);
      if (ret == pid)
	return status == 0;
      usleep (1000);
      xclock_gettime (CLOCK_MONOTONIC, &now);
    }
  while (now.tv_sec - start.tv_sec <= PATIENCE);

  kill (pid, SIGKILL);
  xwaitpid (pid, &status, 0);
  return false;
}

/* Fork again and again while other threads call OTHERS, and call CHILD in the
   children.  Return whether all of them came to their end.  */
static bool
check_child (void (*others) (void), void (*child) (void))
{
  main_thread = pthread_self ();
  for (int i = 0; i < THREADS; ++i)
    xpthread_create (NULL, again, others);

  for (int i = 0; i < FORKS; ++i)
    {
      pid_t pid = xfork ();
      if (pid == 0)
	{
	  child ();
	  _exit (0);
	}
      if (! ends (pid))
	{
	  printf ("child %d does not end\n", i);
	  return false;
	}
    }
  return true;
}

/* The child must not give up a mutex which the parent has locked.  */
static void
check_robust (void)
{
  pthread_mutexattr_t attr;
  pthread_mutex_t *mutex = xmmap (NULL, sizeof *mutex, PROT_READ | PROT_WRITE,
				  MAP_ANONYMOUS | MAP_SHARED, -1);
  xpthread_mutexattr_init (&attr);
  xpthread_mutexattr_setpshared (&attr, PTHREAD_PROCESS_SHARED);
  xpthread_mutexattr_setrobust (&attr, PTHREAD_MUTEX_ROBUST);
  xpthread_mutex_init (mutex, &attr);
  xpthread_mutex_lock (mutex);

  main_thread = pthread_self ();
  pid_t pid = xfork ();
  if (pid == 0)
    end_first ();
  TEST_VERIFY (ends (pid));

  pid = xfork ();
  if (pid == 0)
    _exit (pthread_mutex_trylock (mutex) != EBUSY);
  TEST_VERIFY (ends (pid));
  TEST_COMPARE (pthread_mutex_unlock (mutex), 0);
}

static pthread_once_t control = PTHREAD_ONCE_INIT;
static pthread_barrier_t inside;
static int runs;

static void
never_ready (void)
{
  xpthread_barrier_wait (&inside);
  while (1)
    pause ();
}

static void
ready (void)
{
  ++runs;
}

static void *
run_once (void *arg)
{
  pthread_once (&control, never_ready);
  return NULL;
}

/* The child must run a routine again which a thread of the parent was just
   running.  */
static void
check_once (void)
{
  xpthread_barrier_init (&inside, NULL, 2);
  xpthread_create (NULL, run_once, NULL);
  xpthread_barrier_wait (&inside);

  pid_t pid = xfork ();
  if (pid == 0)
    {
      pthread_once (&control, ready);
      pthread_once (&control, ready);
      _exit (runs != 1);
    }
  TEST_VERIFY (ends (pid));
}

static void *
read_host_conf (void *arg)
{
  /* This stays inside the one-time reading of /etc/host.conf: the file named
     by RESOLV_HOST_CONF is a fifo and nobody writes into it.  */
  /* res_init () takes the configuration of a preinitialized state directly
     (has_preinit_values () in res_init.c) and does not go through
     __resolv_conf_get_current (), which holds a lock while the
     configuration is read; a fork in the middle of that would leave the
     child with that lock held.  */
  _res.retrans = 7;
  res_init ();
  return NULL;
}

/* A thread is inside the one-time read of the resolver's configuration while
   the child is forked.  The child replaces the fifo by a plain file and must
   get an answer from res_init (); it must not wait for the thread of the
   parent, which it does not have.  */
static void
check_resolv_once (void)
{
  char *dir = support_create_temp_directory ("tst-fork-resolv");
  char *path = xasprintf ("%s/host.conf", dir);
  if (mkfifo (path, 0600) != 0)
    FAIL_EXIT1 ("mkfifo %s: %m", path);
  add_temp_file (path);
  TEST_VERIFY_EXIT (setenv ("RESOLV_HOST_CONF", path, 1) == 0);

  /* One thread goes in and stays there.  */
  xpthread_create (NULL, read_host_conf, NULL);
  usleep (100000);

  pid_t pid = xfork ();
  if (pid == 0)
    {
      if (unlink (path) != 0)
	_exit (1);
      int fd = open (path, O_CREAT | O_WRONLY, 0600);
      if (fd < 0)
	_exit (1);
      close (fd);

      _exit (res_init () != 0);
    }
  TEST_VERIFY (ends (pid));
}

static int
do_test (int argc, char **argv)
{
  struct sigaction sa;
  memset (&sa, 0, sizeof sa);
  sa.sa_handler = note_signal;
  sigemptyset (&sa.sa_mask);
  TEST_VERIFY_EXIT (sigaction (SIGUSR1, &sa, NULL) == 0);

  /* One case only, by its name: a case which leaves threads behind is run
     alone; the others would find them.  */
  if (argc > 1)
    {
      for (int i = 0; i < array_length (cases); ++i)
	if (strcmp (cases[i].name, argv[1]) == 0)
	  {
	    if (! check_child (cases[i].others, cases[i].child))
	      FAIL ("%s", cases[i].name);
	    printf ("%s: all children end\n", cases[i].name);
	    return 0;
	  }
      FAIL_EXIT1 ("no case named \"%s\"", argv[1]);
    }

  check_robust ();

  for (int i = 0; i < array_length (cases); ++i)
    {
      /* A process of its own, as the threads stay.  */
      pid_t pid = xfork ();
      if (pid == 0)
	_exit (! check_child (cases[i].others, cases[i].child));
      int status;
      xwaitpid (pid, &status, 0);
      if (status != 0)
	FAIL ("%s", cases[i].name);
      else
	printf ("%s: all children end\n", cases[i].name);
    }

  check_once ();
  check_resolv_once ();
  return 0;
}

#define TIMEOUT 120
#define TEST_FUNCTION_ARGV do_test
#include <support/test-driver.c>
