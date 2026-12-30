/* No LD_ORIGIN_PATH in the environment of a program on the Hurd.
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

/* The exec server of the Hurd puts LD_ORIGIN_PATH into the environment
   when it starts a program by an absolute file name: the directory of the
   program, for the dynamic linker to expand $ORIGIN.  The C library reads
   it and takes the entry out of the environment again: the program and the
   programs it starts do not see it, and a program started without a file
   name (fexecve) does not take over the directory of its parent.  $ORIGIN
   of the program itself still works, for a dlopen later as well.

   The program starts itself again by its absolute path: once with an
   empty environment (it must see none), once with two variables (it must
   see these two, in the same order), and once by fexecve from a copy of
   itself in another directory (it must not see the directory of that
   copy).  Each time it also dlopens a module beside it by $ORIGIN.  */

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <support/check.h>
#include <support/support.h>
#include <support/temp_file.h>
#include <support/xunistd.h>

#ifndef STATIC_TEST
# include <dlfcn.h>
#endif

/* The variable which the exec server puts into the environment.  */
#define VAR "LD_ORIGIN_PATH"

/* 1 when the environment holds an entry NAME=...  */
static int
in_environment (const char *name)
{
  size_t len = strlen (name);

  for (char **e = environ; *e != NULL; ++e)
    if (strncmp (*e, name, len) == 0 && (*e)[len] == '=')
      return 1;
  return 0;
}

/* This program's path, made absolute from ARGV0.  */
static char *
program_path (const char *argv0)
{
  if (argv0[0] == '/')
    return xstrdup (argv0);

  char *cwd = getcwd (NULL, 0);
  if (cwd == NULL)
    FAIL_EXIT1 ("getcwd: %m");
  char *path = xasprintf ("%s/%s", cwd, argv0);
  free (cwd);
  return path;
}

/* The module beside this program, by $ORIGIN.  */
static void
check_module (void)
{
#ifndef STATIC_TEST
  void *handle = dlopen ("$ORIGIN/tst-origin-env-mod.so", RTLD_NOW);
  if (handle == NULL)
    FAIL_EXIT1 ("dlopen $ORIGIN/tst-origin-env-mod.so: %s", dlerror ());
  int (*value) (void)
    = (int (*) (void)) dlsym (handle, "tst_origin_env_mod_value");
  if (value == NULL)
    FAIL_EXIT1 ("dlsym: %s", dlerror ());
  if (value () != 42)
    FAIL_EXIT1 ("the module returned %d", value ());
#endif
}

/* A copy of this program in another directory, and the real program that
   the copy starts by fexecve: it must not inherit the directory of the
   copy as LD_ORIGIN_PATH.  */
static void
check_fexecve (const char *self)
{
  char *dir = support_create_temp_directory ("tst-origin-env-");
  char *copy = xasprintf ("%s/copy", dir);
  int in = xopen (self, O_RDONLY, 0);
  int out = xopen (copy, O_CREAT | O_WRONLY | O_TRUNC, 0755);
  char buf[4096];
  ssize_t n;

  while ((n = read (in, buf, sizeof buf)) > 0)
    xwrite (out, buf, n);
  if (n < 0)
    FAIL_EXIT1 ("read %s: %m", self);
  xclose (out);
  xclose (in);
  xchmod (copy, 0755);

  /* The copy is started by its absolute path: the exec server puts the
     directory of the copy into its environment.  The copy starts this
     program by fexecve, which has no file name.  */
  pid_t pid = xfork ();
  if (pid == 0)
    {
      char *args[] = { copy, "fexec-start", (char *) self, NULL };
      execve (copy, args, environ);
      FAIL_EXIT1 ("execve %s: %m", copy);
    }

  int status;
  xwaitpid (pid, &status, 0);
  if (! (WIFEXITED (status) && WEXITSTATUS (status) == 0))
    FAIL_EXIT1 ("the copy or the program it started failed: status %#x",
		status);
  free (copy);
  free (dir);
}

int
main (int argc, char *argv[])
{
  if (argc > 1 && strcmp (argv[1], "empty") == 0)
    {
      if (environ[0] != NULL)
	FAIL_EXIT1 ("an empty environment arrived with %s", environ[0]);
      check_module ();
      return 0;
    }

  if (argc > 1 && strcmp (argv[1], "two") == 0)
    {
      if (environ[0] == NULL || strcmp (environ[0], "FOO=1") != 0
	  || environ[1] == NULL || strcmp (environ[1], "BAR=2") != 0
	  || environ[2] != NULL)
	FAIL_EXIT1 ("the environment is not FOO=1 BAR=2: %s %s %s",
		    environ[0] != NULL ? environ[0] : "-",
		    environ[1] != NULL ? environ[1] : "-",
		    environ[2] != NULL ? environ[2] : "-");
      check_module ();
      return 0;
    }

  if (argc > 1 && strcmp (argv[1], "fexec-start") == 0)
    {
      int fd = xopen (argv[2], O_RDONLY, 0);
      char *args[] = { argv[2], "fexec-child", NULL };

      fexecve (fd, args, environ);
      FAIL_EXIT1 ("fexecve %s: %m", argv[2]);
    }

  if (argc > 1 && strcmp (argv[1], "fexec-child") == 0)
    {
      if (in_environment (VAR))
	FAIL_EXIT1 ("the program started by fexecve sees %s=%s",
		    VAR, getenv (VAR));
      return 0;
    }

  /* The driver: this program by its own absolute path.  */
  char *self = program_path (argv[0]);
  char *args_empty[] = { self, "empty", NULL };
  char *env_empty[] = { NULL };
  char *args_two[] = { self, "two", NULL };
  char *env_two[] = { "FOO=1", "BAR=2", NULL };
  pid_t pid;
  int status;

  pid = xfork ();
  if (pid == 0)
    {
      execve (self, args_empty, env_empty);
      FAIL_EXIT1 ("execve %s: %m", self);
    }
  xwaitpid (pid, &status, 0);
  if (! (WIFEXITED (status) && WEXITSTATUS (status) == 0))
    FAIL_EXIT1 ("with an empty environment the program failed: status %#x",
		status);

  pid = xfork ();
  if (pid == 0)
    {
      execve (self, args_two, env_two);
      FAIL_EXIT1 ("execve %s: %m", self);
    }
  xwaitpid (pid, &status, 0);
  if (! (WIFEXITED (status) && WEXITSTATUS (status) == 0))
    FAIL_EXIT1 ("with two variables the program failed: status %#x", status);

  check_fexecve (self);

  free (self);
  return 0;
}
