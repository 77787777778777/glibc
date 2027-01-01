/* timer_delete in a SIGEV_THREAD notification, and in two notifications which
   delete each other's timer, returns.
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

#include <errno.h>
#include <pthread.h>
#include <signal.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include <support/check.h>

static timer_t self_t;
static volatile int self_deleted;
static volatile int self_ret = -1;

static void
cb_self (union sigval v)
{
  (void) v;
  int r = timer_delete (self_t);
  self_ret = r;
  __atomic_store_n (&self_deleted, 1, __ATOMIC_SEQ_CST);
}

static int
child_self (int periodic)
{
  struct sigevent ev;
  struct itimerspec it;

  memset (&ev, 0, sizeof ev);
  ev.sigev_notify = SIGEV_THREAD;
  ev.sigev_notify_function = cb_self;
  if (timer_create (CLOCK_MONOTONIC, &ev, &self_t) != 0)
    return 1;
  memset (&it, 0, sizeof it);
  it.it_value.tv_nsec = 100000000;
  if (periodic)
    it.it_interval.tv_nsec = 100000000;
  if (timer_settime (self_t, 0, &it, NULL) != 0)
    return 1;
  for (int i = 0; i < 4000; i++)
    {
      if (__atomic_load_n (&self_deleted, __ATOMIC_SEQ_CST))
	return self_ret == 0 ? 0 : 1;
      usleep (1000);
    }
  return 1;
}

static int
child_one_shot (void)
{
  return child_self (0);
}

static int
child_periodic (void)
{
  return child_self (1);
}

static timer_t ta, tb;
static volatile int a_in, b_in, a_done, b_done;
static volatile int a_ret = -1, b_ret = -1;

static void
cb_a (union sigval v)
{
  (void) v;
  if (__atomic_exchange_n (&a_done, 1, __ATOMIC_SEQ_CST))
    return;
  __atomic_store_n (&a_in, 1, __ATOMIC_SEQ_CST);
  for (int i = 0; i < 4000; i++)
    {
      if (__atomic_load_n (&b_in, __ATOMIC_SEQ_CST))
	break;
      usleep (1000);
    }
  a_ret = timer_delete (tb);
  __atomic_store_n (&a_done, 2, __ATOMIC_SEQ_CST);
}

static void
cb_b (union sigval v)
{
  (void) v;
  if (__atomic_exchange_n (&b_done, 1, __ATOMIC_SEQ_CST))
    return;
  __atomic_store_n (&b_in, 1, __ATOMIC_SEQ_CST);
  for (int i = 0; i < 4000; i++)
    {
      if (__atomic_load_n (&a_in, __ATOMIC_SEQ_CST))
	break;
      usleep (1000);
    }
  b_ret = timer_delete (ta);
  __atomic_store_n (&b_done, 2, __ATOMIC_SEQ_CST);
}

static int
child_mutual (void)
{
  struct sigevent ea, eb;
  struct itimerspec it;

  memset (&ea, 0, sizeof ea);
  memset (&eb, 0, sizeof eb);
  ea.sigev_notify = SIGEV_THREAD;
  ea.sigev_notify_function = cb_a;
  eb.sigev_notify = SIGEV_THREAD;
  eb.sigev_notify_function = cb_b;
  if (timer_create (CLOCK_REALTIME, &ea, &ta) != 0
      || timer_create (CLOCK_MONOTONIC, &eb, &tb) != 0)
    return 1;
  memset (&it, 0, sizeof it);
  it.it_value.tv_nsec = 100000000;
  it.it_interval.tv_nsec = 100000000;
  if (timer_settime (ta, 0, &it, NULL) != 0
      || timer_settime (tb, 0, &it, NULL) != 0)
    return 1;
  for (int i = 0; i < 4000; i++)
    {
      if (__atomic_load_n (&a_done, __ATOMIC_SEQ_CST) == 2
	  && __atomic_load_n (&b_done, __ATOMIC_SEQ_CST) == 2)
	return a_ret == 0 && b_ret == 0 ? 0 : 1;
      usleep (1000);
    }
  return 1;
}

static void
run (const char *what, int (*fn) (void))
{
  pid_t pid = fork ();
  TEST_VERIFY_EXIT (pid >= 0);
  if (pid == 0)
    _exit (fn ());
  int st, waited = 0;
  while (waited < 6000)
    {
      if (waitpid (pid, &st, WNOHANG) == pid)
	{
	  if (!(WIFEXITED (st) && WEXITSTATUS (st) == 0))
	    FAIL ("%s: timer_delete did not return 0", what);
	  return;
	}
      usleep (1000);
      waited++;
    }
  kill (pid, SIGKILL);
  waitpid (pid, &st, 0);
  FAIL ("%s: timer_delete hung", what);
}

static int
do_test (void)
{
  run ("own one-shot notification", child_one_shot);
  run ("own periodic notification", child_periodic);
  run ("mutual delete", child_mutual);
  return 0;
}

#include <support/test-driver.c>
