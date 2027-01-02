/* Test that an ending thread does not write to its robust mutex too late.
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

/* An ending thread gives up the robust mutex that it holds, and then wakes
   a waiter.  The waiter can have the mutex by then, because waiters look at
   it from time to time.  tst-robust-exit-mod.c delays each wake-up that
   also writes to the word, so that the write would come long after that.  */

#include <errno.h>
#include <pthread.h>
#include <semaphore.h>
#include <unistd.h>

#include <support/check.h>
#include <support/xthread.h>

static pthread_mutex_t mutex;
static sem_t locked, end_owner, recovered, end_waiter;

static void *
owner (void *arg)
{
  TEST_COMPARE (pthread_mutex_lock (&mutex), 0);
  sem_post (&locked);
  sem_wait (&end_owner);
  return NULL;
}

static void *
waiter (void *arg)
{
  TEST_COMPARE (pthread_mutex_lock (&mutex), EOWNERDEAD);
  sem_post (&recovered);
  sem_wait (&end_waiter);
  TEST_COMPARE (pthread_mutex_consistent (&mutex), 0);
  TEST_COMPARE (pthread_mutex_unlock (&mutex), 0);
  return NULL;
}

static int
do_test (void)
{
  pthread_mutexattr_t attr;
  pthread_t first, second;

  sem_init (&locked, 0, 0);
  sem_init (&end_owner, 0, 0);
  sem_init (&recovered, 0, 0);
  sem_init (&end_waiter, 0, 0);
  xpthread_mutexattr_init (&attr);
  xpthread_mutexattr_setrobust (&attr, PTHREAD_MUTEX_ROBUST);
  xpthread_mutex_init (&mutex, &attr);
  xpthread_mutexattr_destroy (&attr);

  first = xpthread_create (NULL, owner, NULL);
  sem_wait (&locked);
  second = xpthread_create (NULL, waiter, NULL);
  usleep (20000);
  sem_post (&end_owner);
  sem_wait (&recovered);
  xpthread_join (first);

  TEST_COMPARE (pthread_mutex_trylock (&mutex), EBUSY);
  sem_post (&end_waiter);
  xpthread_join (second);
  TEST_COMPARE (pthread_mutex_destroy (&mutex), 0);
  return 0;
}

#include <support/test-driver.c>
