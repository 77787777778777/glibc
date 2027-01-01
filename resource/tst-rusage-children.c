/* Test that the processor time of ended children is counted.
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
#include <stdio.h>
#include <stdlib.h>
#include <sys/resource.h>
#include <sys/times.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include <support/check.h>
#include <support/xunistd.h>

/* A child uses so much processor time, in milliseconds.  At least half of
   it has to be there afterwards: the kernel may count in large steps.  */
enum { BURN = 400 };

static void
burn (void)
{
  clock_t start = clock ();
  TEST_VERIFY_EXIT (start != (clock_t) -1);
  while (clock () - start < BURN * (CLOCKS_PER_SEC / 1000))
    ;
}

/* What all children together have used so far, in milliseconds, as
   getrusage and times tell it.  */
static long int
used_rusage (void)
{
  struct rusage usage;
  TEST_COMPARE (getrusage (RUSAGE_CHILDREN, &usage), 0);
  return ((usage.ru_utime.tv_sec + usage.ru_stime.tv_sec) * 1000L
	  + (usage.ru_utime.tv_usec + usage.ru_stime.tv_usec) / 1000);
}

static long int
used_times (void)
{
  struct tms tms;
  TEST_VERIFY (times (&tms) != (clock_t) -1);
  return (tms.tms_cutime + tms.tms_cstime) * 1000L / sysconf (_SC_CLK_TCK);
}

/* Run a child, or a child with a child of its own, until it has ended.  */
static void
run (int grandchild)
{
  int status;
  pid_t pid = xfork ();
  if (pid == 0)
    {
      if (grandchild)
	run (0);
      else
	burn ();
      _exit (0);
    }
  xwaitpid (pid, &status, 0);
  TEST_COMPARE (status, 0);
}

static int
do_test (void)
{
  TEST_COMPARE (used_rusage (), 0);
  TEST_COMPARE (used_times (), 0);

  for (int grandchild = 0; grandchild <= 1; grandchild++)
    {
      long int rusage = used_rusage (), times = used_times ();
      run (grandchild);
      rusage = used_rusage () - rusage;
      times = used_times () - times;
      printf ("info: a %s used %ld ms (getrusage), %ld ms (times)\n",
	      grandchild ? "grandchild" : "child", rusage, times);
      TEST_VERIFY (rusage >= BURN / 2);
      /* Both say the same, but times may count in hundredths of a second.  */
      TEST_VERIFY (labs (times - rusage) <= 100);
    }

  /* There is nobody else to ask about.  */
  struct rusage usage;
  errno = 0;
  TEST_COMPARE (getrusage (RUSAGE_CHILDREN + 1000, &usage), -1);
  TEST_COMPARE (errno, EINVAL);

  return 0;
}

#include <support/test-driver.c>
