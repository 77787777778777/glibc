/* kill () must not wait for ever for a process whose signal thread does not
   answer.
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

/* A child stops its own signal thread and answers nothing at its message
   port.  kill (pid, 0) and kill (pid, SIGUSR1) must return 0 within 3
   seconds; when the child's signal thread is resumed, the SIGUSR1 must
   arrive.  The same for a child whose whole task is suspended.  With the
   child's message queue full, kill must return EAGAIN within 3 seconds.  A
   process without permission gets EPERM at once, also when it is mute.  A
   timer of 10 ms that runs a handler changes none of this, and a signal
   that finds room in the queue meanwhile arrives once.  A signal to
   oneself is delivered when kill returns, and with a process that answers
   kill never fails.  */

#include <errno.h>
#include <mach.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>
#include <hurd.h>
#include <hurd/process.h>

#include <support/check.h>

#define LIMIT_MS 3000		/* kill must return within this */
#define STEP_MS 5000		/* what we wait for a child */

#define RPCID_SIG_POST 23000

struct sigpost_request
{
  mach_msg_header_t head;
  mach_msg_type_t signaltype;
  int signal;
  mach_msg_type_t sigcode_type;
  natural_t sigcode;
  mach_msg_type_t refporttype;
  mach_port_name_inlined_t refport;
};

struct ctl
{
  volatile int ready[6];
  volatile int wake[6];
  volatile int got[6];
  volatile int self_got;
  volatile int e_setup_err;
  volatile int e_ret;
  volatile int e_errno;
  volatile int e_ms;
  volatile int e_done;
  volatile int g_setup_err;
  volatile int g_ret;
  volatile int g_errno;
  volatile int g_ms;
  volatile int g_done;
};

static struct ctl *ctl;

static double
now_ms (void)
{
  struct timespec ts;

  TEST_COMPARE (clock_gettime (CLOCK_MONOTONIC, &ts), 0);
  return ts.tv_sec * 1000.0 + ts.tv_nsec / 1000000.0;
}

static int
wait_flag (volatile int *p, int val, int ms)
{
  double end = now_ms () + ms;

  while (*p != val)
    {
      if (now_ms () > end)
	return 0;
      usleep (1000);
    }
  return 1;
}

static volatile int *handler_flag;

static void
usr1_handler (int sig)
{
  (void) sig;
  if (handler_flag)
    ++*handler_flag;
}

/* The handler of the interval timer of case F.  The tick at which it stops
   the timer is past 400: the timer runs four seconds, so that even a kill
   which begins its second again with every signal ends.  */
static volatile sig_atomic_t alarm_ticks;

/* A flag which the handler sets at the 20th tick.  */
static volatile int *alarm_wakes;

static void
alarm_handler (int sig)
{
  (void) sig;

  alarm_ticks++;
  if (alarm_ticks == 20 && alarm_wakes)
    *alarm_wakes = 1;
  if (alarm_ticks > 400)
    {
      struct itimerval none;

      memset (&none, 0, sizeof none);
      setitimer (ITIMER_REAL, &none, NULL);
    }
}

/* Let a timer of 10 ms run alarm_handler.  */
static void
start_timer (void)
{
  struct sigaction sa;
  struct itimerval it;

  memset (&sa, 0, sizeof sa);
  sa.sa_handler = alarm_handler;
  sigemptyset (&sa.sa_mask);
  TEST_COMPARE (sigaction (SIGALRM, &sa, NULL), 0);
  memset (&it, 0, sizeof it);
  it.it_value.tv_usec = 10000;
  it.it_interval.tv_usec = 10000;
  alarm_ticks = 0;
  TEST_COMPARE (setitimer (ITIMER_REAL, &it, NULL), 0);
}

static void
stop_timer (void)
{
  struct itimerval none;

  memset (&none, 0, sizeof none);
  TEST_COMPARE (setitimer (ITIMER_REAL, &none, NULL), 0);
}

static void
install_handler (volatile int *flag)
{
  struct sigaction sa;

  memset (&sa, 0, sizeof sa);
  sa.sa_handler = usr1_handler;
  sigemptyset (&sa.sa_mask);
  TEST_COMPARE (sigaction (SIGUSR1, &sa, NULL), 0);
  handler_flag = flag;
}

static thread_t kept_sig;
static int kept_resumed;

/* Stop the signal thread: after a fork there is only the calling thread and
   the signal thread.  */
static void
mute_signal_thread (void)
{
  thread_array_t threads;
  mach_msg_type_number_t n;
  thread_t self;

  TEST_COMPARE (task_threads (mach_task_self (), &threads, &n), 0);
  TEST_COMPARE (n, 2);
  self = mach_thread_self ();
  kept_sig = threads[0] == self ? threads[1] : threads[0];
  for (mach_msg_type_number_t i = 0; i < n; i++)
    if (threads[i] != kept_sig)
      mach_port_deallocate (mach_task_self (), threads[i]);
  munmap (threads, n * sizeof (thread_t));
  TEST_COMPARE (thread_suspend (kept_sig), 0);
}

/* Keep the child alive and resume its signal thread when told.  */
static void
child_loop (int slot, int muted)
{
  mach_port_t port = mach_reply_port ();

  ctl->ready[slot] = 1;
  for (;;)
    {
      mach_msg_header_t header;

      mach_msg (&header, MACH_RCV_MSG | MACH_RCV_TIMEOUT, 0, sizeof header,
		port, 20, MACH_PORT_NULL);
      if (muted && !kept_resumed && ctl->wake[slot])
	{
	  TEST_COMPARE (thread_resume (kept_sig), 0);
	  kept_resumed = 1;
	}
    }
}

/* Return how long a kill took and its result.  */
static int
timed_kill (pid_t pid, int sig, int *err, long *ms)
{
  double t0 = now_ms ();
  int r;

  errno = 0;
  r = kill (pid, sig);
  *err = errno;
  *ms = (long) (now_ms () - t0 + 0.5);
  return r;
}

/* End a child.  SIGKILL needs no answer from it.  */
static void
end_child (pid_t pid)
{
  int status;

  TEST_COMPARE (kill (pid, SIGKILL), 0);
  TEST_COMPARE (waitpid (pid, &status, 0), pid);
}

static void
sigpost_init (struct sigpost_request *m, mach_port_t msgport,
	      mach_port_t refport)
{
  memset (m, 0, sizeof *m);
  m->head.msgh_bits = MACH_MSGH_BITS_COMPLEX
    | MACH_MSGH_BITS (MACH_MSG_TYPE_COPY_SEND, 0);
  m->head.msgh_size = sizeof *m;
  m->head.msgh_remote_port = msgport;
  m->head.msgh_local_port = MACH_PORT_NULL;
  m->head.msgh_seqno = 0;
  m->head.msgh_id = RPCID_SIG_POST;

  m->signaltype.msgt_name = MACH_MSG_TYPE_INTEGER_32;
  m->signaltype.msgt_size = 32;
  m->signaltype.msgt_number = 1;
  m->signaltype.msgt_inline = TRUE;
  m->signaltype.msgt_longform = FALSE;
  m->signaltype.msgt_deallocate = FALSE;
  m->signaltype.msgt_unused = 0;
  m->signal = 0;

  m->sigcode_type.msgt_name = MACH_MSG_TYPE_INTEGER_32;
  m->sigcode_type.msgt_size = 32;
  m->sigcode_type.msgt_number = 1;
  m->sigcode_type.msgt_inline = TRUE;
  m->sigcode_type.msgt_longform = FALSE;
  m->sigcode_type.msgt_deallocate = FALSE;
  m->sigcode_type.msgt_unused = 0;
  m->sigcode = 0;

  m->refporttype.msgt_name = MACH_MSG_TYPE_COPY_SEND;
  m->refporttype.msgt_size = 8 * sizeof (mach_port_name_inlined_t);
  m->refporttype.msgt_number = 1;
  m->refporttype.msgt_inline = TRUE;
  m->refporttype.msgt_longform = FALSE;
  m->refporttype.msgt_deallocate = FALSE;
  m->refporttype.msgt_unused = 0;
  m->refport.name = refport;
}

/* Fill the message queue of MSGPORT; return how many went in.  */
static int
fill_queue (mach_port_t msgport, int *full)
{
  int accepted = 0;

  *full = 0;
  for (int i = 0; i < 12 && !*full; i++)
    {
      struct sigpost_request m;
      mach_msg_return_t mr;

      sigpost_init (&m, msgport, mach_task_self ());
      mr = mach_msg (&m.head, MACH_SEND_MSG | MACH_SEND_TIMEOUT,
		     sizeof m, 0, MACH_PORT_NULL, 0, MACH_PORT_NULL);
      if (mr == MACH_MSG_SUCCESS)
	accepted++;
      else if (mr == MACH_SEND_TIMED_OUT)
	*full = 1;
    }
  return accepted;
}

static int
do_test (void)
{
  pid_t pid;
  int err;
  long ms;

  ctl = mmap (0, getpagesize (), PROT_READ | PROT_WRITE,
	      MAP_SHARED | MAP_ANONYMOUS, -1, 0);
  TEST_VERIFY (ctl != MAP_FAILED);
  memset (ctl, 0, sizeof *ctl);

  /* A: a mute child.  */
  pid = fork ();
  TEST_VERIFY (pid >= 0);
  if (pid == 0)
    {
      install_handler (&ctl->got[0]);
      mute_signal_thread ();
      child_loop (0, 1);
    }
  TEST_VERIFY (wait_flag (&ctl->ready[0], 1, STEP_MS));

  TEST_COMPARE (timed_kill (pid, 0, &err, &ms), 0);
  printf ("kill (pid, 0) of a mute process: 0, errno %d, %ld ms\n", err, ms);
  TEST_VERIFY (ms <= LIMIT_MS);
  TEST_COMPARE (err, 0);

  TEST_COMPARE (timed_kill (pid, SIGUSR1, &err, &ms), 0);
  printf ("kill (pid, SIGUSR1) of a mute process: 0, errno %d, %ld ms\n",
	  err, ms);
  TEST_VERIFY (ms <= LIMIT_MS);
  TEST_COMPARE (err, 0);

  ctl->wake[0] = 1;
  TEST_VERIFY (wait_flag (&ctl->got[0], 1, STEP_MS));
  printf ("the mute child got SIGUSR1 when its signal thread ran\n");
  end_child (pid);

  /* B: a child whose task is suspended.  */
  pid = fork ();
  TEST_VERIFY (pid >= 0);
  if (pid == 0)
    {
      install_handler (&ctl->got[1]);
      child_loop (1, 0);
    }
  TEST_VERIFY (wait_flag (&ctl->ready[1], 1, STEP_MS));
  {
    task_t task;

    TEST_COMPARE (proc_pid2task (getproc (), pid, &task), 0);
    TEST_COMPARE (task_suspend (task), 0);

    TEST_COMPARE (timed_kill (pid, 0, &err, &ms), 0);
    printf ("kill (pid, 0) of a task-suspended process: 0, errno %d, "
	    "%ld ms\n", err, ms);
    TEST_VERIFY (ms <= LIMIT_MS);
    TEST_COMPARE (err, 0);

    TEST_COMPARE (timed_kill (pid, SIGUSR1, &err, &ms), 0);
    printf ("kill (pid, SIGUSR1) of a task-suspended process: 0, errno %d, "
	    "%ld ms\n", err, ms);
    TEST_VERIFY (ms <= LIMIT_MS);
    TEST_COMPARE (err, 0);

    TEST_COMPARE (task_resume (task), 0);
    TEST_COMPARE (mach_port_deallocate (mach_task_self (), task), 0);
  }
  TEST_VERIFY (wait_flag (&ctl->got[1], 1, STEP_MS));
  printf ("the task-suspended child got SIGUSR1 when it was resumed\n");
  end_child (pid);

  /* C: a mute child whose message queue is full.  */
  pid = fork ();
  TEST_VERIFY (pid >= 0);
  if (pid == 0)
    {
      install_handler (&ctl->got[2]);
      mute_signal_thread ();
      child_loop (2, 1);
    }
  TEST_VERIFY (wait_flag (&ctl->ready[2], 1, STEP_MS));
  {
    mach_port_t msgport = MACH_PORT_NULL;
    int full, accepted, r;

    TEST_COMPARE (proc_getmsgport (getproc (), pid, &msgport), 0);
    accepted = fill_queue (msgport, &full);
    printf ("the queue of the child took %d messages, full %d\n",
	    accepted, full);
    TEST_VERIFY (full);

    r = timed_kill (pid, SIGUSR1, &err, &ms);
    printf ("kill (pid, SIGUSR1), queue full: %d, errno %d, %ld ms\n",
	    r, err, ms);
    TEST_VERIFY (ms <= LIMIT_MS);
    /* The message did not fit: the signal is not in the queue, say so.  */
    TEST_COMPARE (r, -1);
    TEST_COMPARE (err, EAGAIN);

    r = timed_kill (pid, 0, &err, &ms);
    printf ("kill (pid, 0), queue full: %d, errno %d, %ld ms\n", r, err, ms);
    TEST_VERIFY (ms <= LIMIT_MS);
    TEST_COMPARE (r, -1);
    TEST_COMPARE (err, EAGAIN);

    mach_port_deallocate (mach_task_self (), msgport);
  }
  end_child (pid);

  /* D: a sender without permission gets EPERM at once.  */
  {
    pid_t target = fork ();
    TEST_VERIFY (target >= 0);
    if (target == 0)
      {
	install_handler (&ctl->got[3]);
	child_loop (3, 0);
      }
    TEST_VERIFY (wait_flag (&ctl->ready[3], 1, STEP_MS));

    pid_t sender = fork ();
    TEST_VERIFY (sender >= 0);
    if (sender == 0)
      {
	errno = 0;
	if (setuid (65534) != 0)
	  ctl->e_setup_err = errno ?: -1;
	else
	  {
	    int r = timed_kill (target, SIGUSR1, &err, &ms);

	    ctl->e_ret = r;
	    ctl->e_errno = err;
	    ctl->e_ms = (int) ms;
	  }
	ctl->e_done = 1;
	for (;;)
	  pause ();
      }
    TEST_VERIFY (wait_flag (&ctl->e_done, 1, STEP_MS));
    if (ctl->e_setup_err)
      printf ("could not change the uid of the sender: error %d, not tested\n",
	      ctl->e_setup_err);
    else
      {
	printf ("kill without permission: %d, errno %d, %d ms\n",
		ctl->e_ret, ctl->e_errno, ctl->e_ms);
	TEST_COMPARE (ctl->e_ret, -1);
	TEST_COMPARE (ctl->e_errno, EPERM);
	TEST_VERIFY (ctl->e_ms <= LIMIT_MS);
      }
    end_child (sender);
    end_child (target);
  }

  /* E: a signal to oneself is delivered when kill returns.  */
  install_handler (&ctl->self_got);
  {
    double t0 = now_ms ();
    int r = kill (getpid (), SIGUSR1);
    int e = errno;
    double ms = now_ms () - t0;
    printf ("kill (getpid (), SIGUSR1): %d, errno %d, %.0f ms, "
	    "handler ran %d\n", r, e, ms, ctl->self_got);
    TEST_COMPARE (r, 0);
    TEST_COMPARE (ctl->self_got, 1);
  }

  /* F: a timer of 10 ms keeps a handler running while kill waits for the
     mute child, for its answer and then for room in its queue.  The time
     of a wait which a signal interrupts must not begin anew.  Then the
     child runs again while kill waits for room: the signal has to arrive,
     and only once.  */
  {
    pid_t mute = fork ();
    TEST_VERIFY (mute >= 0);
    if (mute == 0)
      {
	install_handler (&ctl->got[4]);
	mute_signal_thread ();
	child_loop (4, 1);
      }
    TEST_VERIFY (wait_flag (&ctl->ready[4], 1, STEP_MS));
    {
      mach_port_t msgport = MACH_PORT_NULL;
      int full, r;

      start_timer ();
      TEST_COMPARE (timed_kill (mute, 0, &err, &ms), 0);
      stop_timer ();
      printf ("kill (pid, 0) of a mute process with a 10 ms timer: 0, "
	      "errno %d, %ld ms, %d timer signals\n",
	      err, ms, (int) alarm_ticks);
      TEST_VERIFY (alarm_ticks > 10);
      TEST_VERIFY (ms <= LIMIT_MS);
      TEST_COMPARE (err, 0);

      TEST_COMPARE (proc_getmsgport (getproc (), mute, &msgport), 0);
      fill_queue (msgport, &full);
      TEST_VERIFY (full);
      start_timer ();
      r = timed_kill (mute, SIGUSR1, &err, &ms);
      stop_timer ();
      printf ("kill (pid, SIGUSR1), queue full, with a 10 ms timer: %d, "
	      "errno %d, %ld ms, %d timer signals\n",
	      r, err, ms, (int) alarm_ticks);
      TEST_VERIFY (alarm_ticks > 10);
      TEST_VERIFY (ms <= LIMIT_MS);
      TEST_COMPARE (r, -1);
      TEST_COMPARE (err, EAGAIN);
      TEST_COMPARE (mach_port_deallocate (mach_task_self (), msgport), 0);

      TEST_COMPARE (ctl->got[4], 0);
      alarm_wakes = &ctl->wake[4];
      start_timer ();
      TEST_COMPARE (timed_kill (mute, SIGUSR1, &err, &ms), 0);
      stop_timer ();
      alarm_wakes = NULL;
      TEST_VERIFY (wait_flag (&ctl->got[4], 1, STEP_MS));
      usleep (200000);
      printf ("kill (pid, SIGUSR1), the queue is emptied meanwhile: 0, "
	      "errno %d, %ld ms, the signal arrived %d times\n",
	      err, ms, ctl->got[4]);
      TEST_VERIFY (ms <= LIMIT_MS);
      TEST_COMPARE (ctl->got[4], 1);
    }
    end_child (mute);
  }

  /* G: a sender without permission and a child that is mute: what the
     answer is does not depend on the child.  */
  {
    pid_t mute = fork ();
    TEST_VERIFY (mute >= 0);
    if (mute == 0)
      {
	install_handler (&ctl->got[5]);
	mute_signal_thread ();
	child_loop (5, 1);
      }
    TEST_VERIFY (wait_flag (&ctl->ready[5], 1, STEP_MS));

    pid_t sender = fork ();
    TEST_VERIFY (sender >= 0);
    if (sender == 0)
      {
	errno = 0;
	if (setuid (65534) != 0)
	  ctl->g_setup_err = errno ?: -1;
	else
	  {
	    int r = timed_kill (mute, SIGUSR1, &err, &ms);

	    ctl->g_ret = r;
	    ctl->g_errno = err;
	    ctl->g_ms = (int) ms;
	  }
	ctl->g_done = 1;
	for (;;)
	  pause ();
      }
    TEST_VERIFY (wait_flag (&ctl->g_done, 1, STEP_MS));
    if (ctl->g_setup_err)
      printf ("could not change the uid of the sender: error %d, not "
	      "tested\n", ctl->g_setup_err);
    else
      {
	printf ("kill of a mute process without permission: %d, errno %d, "
		"%d ms\n", ctl->g_ret, ctl->g_errno, ctl->g_ms);
	TEST_COMPARE (ctl->g_ret, -1);
	TEST_COMPARE (ctl->g_errno, EPERM);
	TEST_VERIFY (ctl->g_ms <= LIMIT_MS);
      }
    end_child (sender);
    end_child (mute);
  }

  /* H: a process that answers.  The answer can come before kill waits for
     it, or while a handler runs.  */
  {
    int failed = 0;

    pid = fork ();
    TEST_VERIFY (pid >= 0);
    if (pid == 0)
      for (;;)
	pause ();
    err = 0;
    start_timer ();
    for (int i = 0; i < 20000; i++)
      if (kill (pid, 0) != 0 && failed++ == 0)
	err = errno;
    stop_timer ();
    printf ("20000 times kill (pid, 0) of a process that answers: %d failed, "
	    "errno %d\n", failed, err);
    TEST_COMPARE (failed, 0);
    end_child (pid);
  }

  return 0;
}

#include <support/test-driver.c>
