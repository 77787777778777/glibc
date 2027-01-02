/* Test that a destructor of thread-specific data runs without a lock.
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

/* The destructor of an ending thread waits until another thread has made
   and deleted a key.  If the destructor ran with the lock of the keys
   held, both would wait for ever.  */

#include <pthread.h>
#include <semaphore.h>
#include <stdio.h>

#include <support/check.h>
#include <support/xthread.h>

static pthread_key_t key;
static sem_t in_destructor;
static sem_t key_made;
static int calls;

static void
destructor (void *arg)
{
  TEST_VERIFY (arg == &key);
  calls++;
  sem_post (&in_destructor);
  while (sem_wait (&key_made) != 0)
    ;
}

static void *
ending_thread (void *arg)
{
  TEST_COMPARE (pthread_setspecific (key, &key), 0);
  return NULL;
}

static int
do_test (void)
{
  pthread_key_t other;
  pthread_t thread;

  TEST_COMPARE (sem_init (&in_destructor, 0, 0), 0);
  TEST_COMPARE (sem_init (&key_made, 0, 0), 0);
  TEST_COMPARE (pthread_key_create (&key, destructor), 0);

  thread = xpthread_create (NULL, ending_thread, NULL);
  while (sem_wait (&in_destructor) != 0)
    ;
  puts ("the destructor runs");
  TEST_COMPARE (pthread_key_create (&other, NULL), 0);
  TEST_COMPARE (pthread_key_delete (other), 0);
  puts ("a key was made and deleted in the meantime");
  sem_post (&key_made);

  TEST_VERIFY (xpthread_join (thread) == NULL);
  TEST_COMPARE (calls, 1);
  TEST_COMPARE (pthread_key_delete (key), 0);
  return 0;
}

#define TIMEOUT 10
#include <support/test-driver.c>
