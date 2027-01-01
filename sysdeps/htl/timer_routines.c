/* Helper code for POSIX timer implementation on NPTL.
   Copyright (C) 2000-2026 Free Software Foundation, Inc.
   This file is part of the GNU C Library.

   The GNU C Library is free software; you can redistribute it and/or
   modify it under the terms of the GNU Lesser General Public License as
   published by the Free Software Foundation; either version 2.1 of the
   License, or (at your option) any later version.

   The GNU C Library is distributed in the hope that it will be useful,
   but WITHOUT ANY WARRANTY; without even the implied warranty of
   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
   Lesser General Public License for more details.

   You should have received a copy of the GNU Lesser General Public
   License along with the GNU C Library; see the file COPYING.LIB.  If
   not, see <https://www.gnu.org/licenses/>.  */

#include <assert.h>
#include <errno.h>
#include <limits.h>
#include <pthreadP.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <sysdep.h>
#include <time.h>
#include <unistd.h>
#include <sys/syscall.h>

#include "posix-timer.h"
#include <timer_routines.h>
#include <register-atfork.h>
#include <dso_handle.h>

#ifndef DELAYTIMER_MAX
# define DELAYTIMER_MAX INT_MAX
#endif

/* Number of threads used.  */
#define THREAD_MAXNODES	16

/* Array containing the descriptors for the used threads.  */
static struct thread_node thread_array[THREAD_MAXNODES];

/* Static array with the structures for all the timers.  */
struct timer_node __timer_array[TIMER_MAX];

/* Global lock to protect operation on the lists.  */
pthread_mutex_t __timer_mutex = PTHREAD_MUTEX_INITIALIZER;

/* Variable to protect initialization.  */
pthread_once_t __timer_init_once_control = PTHREAD_ONCE_INIT;

/* Nonzero if initialization of timer implementation failed.  */
int __timer_init_failed;

/* Node for the thread used to deliver signals.  */
struct thread_node __timer_signal_thread_rclk;

/* Lists to keep free and used timers and threads.  */
static struct list_head timer_free_list;
static struct list_head thread_free_list;
static struct list_head thread_active_list;


#ifdef __NR_rt_sigqueueinfo
extern int __syscall_rt_sigqueueinfo (int, int, siginfo_t *);
#endif


/* List handling functions.  */
static inline void
list_append (struct list_head *list, struct list_head *newp)
{
  newp->prev = list->prev;
  newp->next = list;
  list->prev->next = newp;
  list->prev = newp;
}

static inline void
list_insbefore (struct list_head *list, struct list_head *newp)
{
  list_append (list, newp);
}

/*
 * Like list_unlink_ip, except that calling it on a node that
 * is already unlinked is disastrous rather than a noop.
 */

static inline void
list_unlink (struct list_head *list)
{
  struct list_head *lnext = list->next, *lprev = list->prev;

  lnext->prev = lprev;
  lprev->next = lnext;
}

static inline struct list_head *
list_first (struct list_head *list)
{
  return list->next;
}

static inline struct list_head *
list_null (struct list_head *list)
{
  return list;
}

static inline struct list_head *
list_next (struct list_head *list)
{
  return list->next;
}

static inline int
list_isempty (struct list_head *list)
{
  return list->next == list;
}


/* Functions build on top of the list functions.  */
static inline struct thread_node *
thread_links2ptr (struct list_head *list)
{
  return (struct thread_node *) ((char *) list
				 - offsetof (struct thread_node, links));
}

static inline struct timer_node *
timer_links2ptr (struct list_head *list)
{
  return (struct timer_node *) ((char *) list
				- offsetof (struct timer_node, links));
}


/* Initialize a newly allocated thread structure.  */
static void
thread_init (struct thread_node *thread, const pthread_attr_t *attr, clockid_t clock_id)
{
  if (attr != NULL)
    thread->attr = *attr;
  else
    {
      __pthread_attr_init (&thread->attr);
      __pthread_attr_setdetachstate (&thread->attr, PTHREAD_CREATE_DETACHED);
    }

  thread->exists = 0;
  thread->forked = 0;
  INIT_LIST_HEAD (&thread->timer_queue);
  __pthread_cond_init (&thread->cond, 0);
  thread->current_timer = 0;
  thread->captured = __pthread_self ();
  thread->clock_id = clock_id;
}


/* Initialize the global lists, and acquire global resources.  Error
   reporting is done by storing a non-zero value to the global variable
   timer_init_failed.  */
static void
init_module (void)
{
  int i;

  INIT_LIST_HEAD (&timer_free_list);
  INIT_LIST_HEAD (&thread_free_list);
  INIT_LIST_HEAD (&thread_active_list);

  for (i = 0; i < TIMER_MAX; ++i)
    {
      list_append (&timer_free_list, &__timer_array[i].links);
      __timer_array[i].inuse = TIMER_FREE;
    }

  for (i = 0; i < THREAD_MAXNODES; ++i)
    list_append (&thread_free_list, &thread_array[i].links);

  thread_init (&__timer_signal_thread_rclk, 0, CLOCK_REALTIME);
}


/* This is a handler executed in a child process after a fork()
   occurs.  It reinitializes the module, resetting all of the data
   structures to their initial state.  The mutex is initialized in
   case it was locked in the parent process.  */
static void
reinit_after_fork (void)
{
  init_module ();
  __pthread_mutex_init (&__timer_mutex, 0);

  /* A fork inside a timer notification leaves that timer thread as the
     child's only thread, still on the stack of thread_func in the middle
     of the callback, though init_module put its node on the free list.
     Make the node the running timer thread it is, so that the child's
     timers are served and the callback can finish.  A node whose thread
     ended may have kept that thread's number, which can be given again:
     only a node whose thread still exists is the caller.  */
  pthread_t self = __pthread_self ();
  for (int i = 0; i < THREAD_MAXNODES; ++i)
    if (thread_array[i].exists && thread_array[i].id == self)
      {
	struct thread_node *thread = &thread_array[i];
	pthread_attr_t attr = thread->attr;
	clockid_t clock_id = thread->clock_id;

	list_unlink (&thread->links);
	thread_init (thread, &attr, clock_id);
	thread->exists = 1;
	thread->forked = 1;
	list_append (&thread_active_list, &thread->links);
	break;
      }
}


/* Called once form pthread_once in timer_init. This initializes the
   module and ensures that reinit_after_fork will be executed in any
   child process.  */
void
__timer_init_once (void)
{
  init_module ();
  __register_atfork (0, 0, reinit_after_fork, __dso_handle);
}


/* Deinitialize a thread that is about to be deallocated.  */
static void
thread_deinit (struct thread_node *thread)
{
  assert (list_isempty (&thread->timer_queue));
  __pthread_cond_destroy (&thread->cond);
}


/* Allocate a thread structure from the global free list.  Global
   mutex lock must be held by caller.  The thread is moved to
   the active list. */
struct thread_node *
__timer_thread_alloc (const pthread_attr_t *desired_attr, clockid_t clock_id)
{
  struct list_head *node = list_first (&thread_free_list);

  if (node != list_null (&thread_free_list))
    {
      struct thread_node *thread = thread_links2ptr (node);
      list_unlink (node);
      thread_init (thread, desired_attr, clock_id);
      list_append (&thread_active_list, node);
      return thread;
    }

  return 0;
}


/* Return a thread structure to the global free list.  Global lock
   must be held by caller.  */
void
__timer_thread_dealloc (struct thread_node *thread)
{
  thread_deinit (thread);
  list_unlink (&thread->links);
  list_append (&thread_free_list, &thread->links);
}


/* Each of our threads which terminates executes this cleanup
   handler. We never terminate threads ourselves; if a thread gets here
   it means that the evil application has killed it.  If the thread has
   timers, these require servicing and so we must hire a replacement
   thread right away.  */

static void
thread_cleanup (void *val)
{
  if (val != NULL)
    {
      struct thread_node *thread = val;

      /* How did the signal thread get killed?  */
      assert (thread != &__timer_signal_thread_rclk);

      __pthread_mutex_lock (&__timer_mutex);

      thread->exists = 0;

      /* We are no longer processing a timer event; the reference taken
	 for the notification goes back.  */
      if (thread->current_timer != NULL)
	timer_delref (thread->current_timer);
      thread->current_timer = 0;

      if (list_isempty (&thread->timer_queue))
	{
	  /* A timer which is still in use may name this thread though it
	     has left the queue: keep the node for it, and let setting the
	     timer again start a thread on it.  */
	  int used = 0;
	  for (int i = 0; i < TIMER_MAX; ++i)
	    if (__timer_array[i].inuse == TIMER_INUSE
		&& __timer_array[i].thread == thread)
	      {
		used = 1;
		break;
	      }
	  if (!used)
	    __timer_thread_dealloc (thread);
	}
      else
	(void) __timer_thread_start (thread);

      __pthread_mutex_unlock (&__timer_mutex);
    }
}


/* Handle a timer which is supposed to go off now.  */
static void
thread_expire_timer (struct thread_node *self, struct timer_node *timer)
{
  self->current_timer = timer; /* Lets timer_delete know timer is running. */

  __pthread_mutex_unlock (&__timer_mutex);

  switch (__builtin_expect (timer->event.sigev_notify, SIGEV_SIGNAL))
    {
    case SIGEV_NONE:
      break;

    case SIGEV_SIGNAL:
#ifdef __NR_rt_sigqueueinfo
      {
	siginfo_t info;

	/* First, clear the siginfo_t structure, so that we don't pass our
	   stack content to other tasks.  */
	memset (&info, 0, sizeof (siginfo_t));
	/* We must pass the information about the data in a siginfo_t
           value.  */
	info.si_signo = timer->event.sigev_signo;
	info.si_code = SI_TIMER;
	info.si_pid = timer->creator_pid;
	info.si_uid = getuid ();
	info.si_value = timer->event.sigev_value;

	INLINE_SYSCALL (rt_sigqueueinfo, 3, info.si_pid, info.si_signo, &info);
      }
#else
      if (__pthread_kill (self->captured, timer->event.sigev_signo) != 0)
	{
	  if (__pthread_kill (self->id, timer->event.sigev_signo) != 0)
	    abort ();
        }
#endif
      break;

    case SIGEV_THREAD:
      timer->event.sigev_notify_function (timer->event.sigev_value);
      break;

    default:
      assert (! "unknown event");
      break;
    }

  __pthread_mutex_lock (&__timer_mutex);

  self->current_timer = 0;
}


/* Set *NS to T in nanoseconds; return 0 when it does not fit in an
   unsigned long long (more than 584 years).  */
static int
timespec_to_ns (const struct timespec *t, unsigned long long *ns)
{
  if (t->tv_sec < 0
      || ((unsigned long long) t->tv_sec
	  > (ULLONG_MAX - (unsigned long long) t->tv_nsec) / 1000000000ULL))
    return 0;
  *ns = (unsigned long long) t->tv_sec * 1000000000ULL + t->tv_nsec;
  return 1;
}


/* Return the first timer in SELF's queue whose time has come, given the
   time on both clocks, or NULL.  Timers measured by different clocks share
   the queue, and setting CLOCK_REALTIME changes their order, so look at all
   of them.  */
static struct timer_node *
thread_due_timer (struct thread_node *self, const struct timespec *realtime,
		  const struct timespec *monotonic)
{
  struct list_head *iter;

  for (iter = list_first (&self->timer_queue);
       iter != list_null (&self->timer_queue);
       iter = list_next (iter))
    {
      struct timer_node *timer = timer_links2ptr (iter);
      const struct timespec *now = (timer->expiry_clock == CLOCK_REALTIME
				    ? realtime : monotonic);

      if (timespec_compare (now, &timer->expirytime) >= 0)
	return timer;
    }

  return NULL;
}


/* Sleep until SELF's queue changes or one of its timers is due.  */
static void
thread_wait (struct thread_node *self)
{
  struct timespec realtime, monotonic, least, left;
  struct list_head *iter;
  int armed = 0, settable = 0;

  __clock_gettime (CLOCK_REALTIME, &realtime);
  __clock_gettime (CLOCK_MONOTONIC, &monotonic);

  for (iter = list_first (&self->timer_queue);
       iter != list_null (&self->timer_queue);
       iter = list_next (iter))
    {
      struct timer_node *timer = timer_links2ptr (iter);
      const struct timespec *now = &monotonic;

      if (timer->expiry_clock == CLOCK_REALTIME)
	{
	  now = &realtime;
	  settable = 1;
	}

      if (timespec_compare (now, &timer->expirytime) >= 0)
	return;

      timespec_sub (&left, &timer->expirytime, now);
      if (!armed || timespec_compare (&left, &least) < 0)
	least = left;
      armed = 1;
    }

  if (!armed)
    {
      /* Insertions must wake up the thread by broadcasting this condition
	 variable.  */
      __pthread_cond_wait (&self->cond, &__timer_mutex);
      return;
    }

  /* Nothing tells that the clock has been set, so while a timer waits for a
     time of CLOCK_REALTIME, look at that clock again every second.  And
     Mach's message timeout is 32 bits of milliseconds, so a timer far
     away must not ask for a wait longer than an hour: it would wrap.  */
  if (settable && least.tv_sec >= 1)
    {
      least.tv_sec = 1;
      least.tv_nsec = 0;
    }
  else if (least.tv_sec >= 3600)
    {
      least.tv_sec = 3600;
      least.tv_nsec = 0;
    }

  timespec_add (&monotonic, &monotonic, &least);
  __pthread_cond_clockwait (&self->cond, &__timer_mutex, CLOCK_MONOTONIC,
			    &monotonic);
}


/* Thread function; executed by each timer thread. The job of this
   function is to wait on the thread's timer queue and expire the
   timers as close to their scheduled time as possible.  */
static void
__attribute__ ((noreturn))
thread_func (void *arg)
{
  struct thread_node *self = arg;

  /* Register cleanup handler, in case rogue application terminates
     this thread.  (This cannot happen to __timer_signal_thread, which
     doesn't invoke application callbacks). */

  pthread_cleanup_push (thread_cleanup, self);

  __pthread_mutex_lock (&__timer_mutex);

  while (1)
    {
      struct timespec realtime, monotonic;
      struct timer_node *timer;

      __clock_gettime (CLOCK_REALTIME, &realtime);
      __clock_gettime (CLOCK_MONOTONIC, &monotonic);

      /* If a timer is due or overdue, remove it from the queue.  If it's
	 a periodic timer, re-compute its new time and requeue it.  Either
	 way, perform the timer expiry.  */
      while ((timer = thread_due_timer (self, &realtime, &monotonic)) != NULL)
	{
	  const struct timespec *now = (timer->expiry_clock == CLOCK_REALTIME
					? &realtime : &monotonic);

	  list_unlink_ip (&timer->links);

	  if (__builtin_expect (timer->value.it_interval.tv_sec, 0) != 0
	      || timer->value.it_interval.tv_nsec != 0)
	    {
	      struct timespec base, late, rem, span;

	      /* The next expiry after the one served now.  */
	      timespec_add (&base, &timer->expirytime,
			    &timer->value.it_interval);
	      timer->overrun_count = 0;
	      if (timespec_compare (&base, now) < 0)
		{
		  unsigned long long dns, ins;

		  timespec_sub (&late, now, &base);
		  if (timespec_compare (&late,
					&timer->value.it_interval) < 0)
		    {
		      /* Less than one interval late.  */
		      timer->overrun_count = 1;
		      timespec_sub (&span, &timer->value.it_interval, &late);
		      timespec_add (&base, now, &span);
		    }
		  else if (timespec_to_ns (&late, &dns)
			   && timespec_to_ns (&timer->value.it_interval,
					      &ins))
		    {
		      unsigned long long q = dns / ins;
		      unsigned long long r = dns % ins;
		      unsigned long long missed = q + (r != 0);

		      timer->overrun_count
			= (missed > (unsigned long long) DELAYTIMER_MAX
			   ? DELAYTIMER_MAX : (int) missed);
		      if (r == 0)
			base = *now;
		      else
			{
			  rem.tv_sec = r / 1000000000;
			  rem.tv_nsec = r % 1000000000;
			  timespec_sub (&span, &timer->value.it_interval,
					&rem);
			  timespec_add (&base, now, &span);
			}
		    }
		  else
		    {
		      /* More than 584 years late: the overruns are past
			 their limit and the phase no longer matters.  */
		      timer->overrun_count = DELAYTIMER_MAX;
		      base = *now;
		    }
		}
	      timer->expirytime = base;
	      __timer_thread_queue_timer (self, timer);
	    }

	  /* The notification or another thread may delete the timer
	     while the notification runs: a reference keeps the node.  */
	  timer_addref (timer);
	  thread_expire_timer (self, timer);
	  if (self->forked)
	    /* A fork in the notification reinitialized the timer module
	       under us; this reference is no longer part of it.  */
	    self->forked = 0;
	  else
	    timer_delref (timer);
	}

      thread_wait (self);
    }
  /* This macro will never be executed since the while loop loops
     forever - but we have to add it for proper nesting.  */
  pthread_cleanup_pop (1);
}


/* Enqueue a timer in the thread's timer queue, in the order of the expiry
   times; timers measured by the same clock are so in wakeup order.  */
void
__timer_thread_queue_timer (struct thread_node *thread,
			    struct timer_node *insert)
{
  struct list_head *iter;

  for (iter = list_first (&thread->timer_queue);
       iter != list_null (&thread->timer_queue);
        iter = list_next (iter))
    {
      struct timer_node *timer = timer_links2ptr (iter);

      if (timespec_compare (&insert->expirytime, &timer->expirytime) < 0)
	  break;
    }

  list_insbefore (iter, &insert->links);
}


/* Start a thread and associate it with the given thread node.  Global
   lock must be held by caller.  */
int
__timer_thread_start (struct thread_node *thread)
{
  int retval = 1;
  sigset_t set, oset;

  assert (!thread->exists);
  thread->exists = 1;

  sigfillset (&set);
  __pthread_sigmask (SIG_SETMASK, &set, &oset);

  if (__pthread_create (&thread->id, &thread->attr,
			(void *(*) (void *)) thread_func, thread) != 0)
    {
      thread->exists = 0;
      retval = -1;
    }

  __pthread_sigmask (SIG_SETMASK, &oset, NULL);

  return retval;
}


void
__timer_thread_wakeup (struct thread_node *thread)
{
  __pthread_cond_broadcast (&thread->cond);
}



/* Search the list of active threads and find one which has matching
   attributes.  Global mutex lock must be held by caller.  */
struct thread_node *
__timer_thread_find_matching (const pthread_attr_t *desired_attr,
			      clockid_t desired_clock_id)
{
  struct list_head *iter = list_first (&thread_active_list);

  while (iter != list_null (&thread_active_list))
    {
      struct thread_node *candidate = thread_links2ptr (iter);

      if (thread_attr_compare (desired_attr, &candidate->attr)
	  && desired_clock_id == candidate->clock_id)
	return candidate;

      iter = list_next (iter);
    }

  return NULL;
}


/* Grab a free timer structure from the global free list.  The global
   lock must be held by the caller.  */
struct timer_node *
__timer_alloc (void)
{
  struct list_head *node = list_first (&timer_free_list);

  if (node != list_null (&timer_free_list))
    {
      struct timer_node *timer = timer_links2ptr (node);
      list_unlink_ip (node);
      timer->inuse = TIMER_INUSE;
      timer->refcount = 1;
      /* A new timer starts without expirations behind it.  */
      timer->overrun_count = 0;
      return timer;
    }

  return NULL;
}


/* Return a timer structure to the global free list.  The global lock
   must be held by the caller.  */
void
__timer_dealloc (struct timer_node *timer)
{
  assert (timer->refcount == 0);
  timer->thread = NULL;	/* Break association between timer and thread.  */
  timer->inuse = TIMER_FREE;
  list_append (&timer_free_list, &timer->links);
}
