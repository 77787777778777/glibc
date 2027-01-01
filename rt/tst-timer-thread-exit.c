/* A timer whose notification ended its thread is served again when it is
   set again.
   Copyright (C) 2027 Free Software Foundation, Inc.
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

#include <pthread.h>
#include <signal.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include <support/check.h>

static volatile int count;
static timer_t t;

static void
cb (union sigval v)
{
  (void) v;
  int n = __atomic_add_fetch (&count, 1, __ATOMIC_SEQ_CST);
  if (n == 1)
    pthread_exit (NULL);
}

static int
child (void)
{
  struct sigevent ev;
  struct itimerspec it;

  memset (&ev, 0, sizeof ev);
  ev.sigev_notify = SIGEV_THREAD;
  ev.sigev_notify_function = cb;
  if (timer_create (CLOCK_MONOTONIC, &ev, &t) != 0)
    return 1;
  memset (&it, 0, sizeof it);
  it.it_value.tv_nsec = 50000000;
  if (timer_settime (t, 0, &it, NULL) != 0)
    return 1;
  for (int i = 0; i < 4000; i++)
    {
      if (__atomic_load_n (&count, __ATOMIC_SEQ_CST) >= 1)
	break;
      usleep (1000);
    }
  if (__atomic_load_n (&count, __ATOMIC_SEQ_CST) != 1)
    return 1;

  /* The notification's thread is gone; setting the timer again must give
     it a thread.  */
  if (timer_settime (t, 0, &it, NULL) != 0)
    return 1;
  for (int i = 0; i < 6000; i++)
    {
      if (__atomic_load_n (&count, __ATOMIC_SEQ_CST) >= 2)
	return 0;
      usleep (1000);
    }
  return 1;
}

static int
do_test (void)
{
  pid_t pid = fork ();
  TEST_VERIFY_EXIT (pid >= 0);
  if (pid == 0)
    _exit (child ());

  int st, waited = 0;
  while (waited < 8000)
    {
      if (waitpid (pid, &st, WNOHANG) == pid)
	{
	  TEST_VERIFY (WIFEXITED (st) && WEXITSTATUS (st) == 0);
	  return 0;
	}
      usleep (1000);
      waited++;
    }
  kill (pid, SIGKILL);
  waitpid (pid, &st, 0);
  FAIL ("the timer set again after its thread ended did not fire");
  return 0;
}

#include <support/test-driver.c>
