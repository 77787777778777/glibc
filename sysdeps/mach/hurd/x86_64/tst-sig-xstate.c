/* Test that the return from a signal handler restores the vector registers and
   the floating-point control words, and that it still faults when the
   interrupted stack has no room left.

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

#include <pthread.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/platform/x86.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <unistd.h>

#include <support/check.h>
#include <support/xsignal.h>
#include <support/xthread.h>
#include <support/xunistd.h>

#define NREGS 16
#define ALTSTACK_SIZE (256 * 1024)
#define EXIT_FAULTED 42

/* What the interrupted code has in its registers.  */
enum mode
{
  /* The handler runs on the stack of the interrupted code.  */
  SAME_STACK,
  /* The handler runs on the alternate stack.  */
  ALTERNATE_STACK,
  /* The interrupted code is itself a handler on the alternate stack.  */
  NESTED,
  /* A second signal is pending when the handler returns, and its handler is
     run from there.  */
  PENDING,
  MODES
};

static const char *const mode_names[MODES] =
  { "same stack", "alternate stack", "nested on the alternate stack",
    "pending signal delivered on return" };

/* Control words of the two windows, of the handler, and the defaults.  */
static const uint32_t mxcsr_of[] = { 0x5f80, 0x3f80, 0x7f80, 0x1f80 };
static const uint16_t cw_of[] = { 0x0b7f, 0x077f, 0x0f7f, 0x037f };
#define HANDLER 2
#define DEFAULT 3

/* One window per nesting level.  */
static uint8_t want[2][NREGS][32] __attribute__ ((aligned (32)));
static uint8_t got[2][NREGS][32] __attribute__ ((aligned (32)));
static uint8_t scratch[NREGS][32] __attribute__ ((aligned (32)));
static volatile int ready[2], done[2], first_runs, second_sent;
static uint32_t got_mxcsr[2];
static uint16_t got_cw[2];

static bool avx;
static enum mode mode;
static unsigned long stack_offset;
static pthread_t window_thread;

static void
set_control (int which)
{
  asm volatile ("ldmxcsr %0\n\tfldcw %1"
		: : "m" (mxcsr_of[which]), "m" (cw_of[which]));
}

#define REGS "0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15"
#define XMM_CLOBBERS						\
  "xmm0", "xmm1", "xmm2", "xmm3", "xmm4", "xmm5", "xmm6",	\
  "xmm7", "xmm8", "xmm9", "xmm10", "xmm11", "xmm12", "xmm13",	\
  "xmm14", "xmm15"

/* Load WANT into the vector registers, say that they are loaded, wait until
   the signal has been handled, and store them into GOT.  The stack pointer is
   moved first, to OFFSET bytes below a multiple of 64: where the signal frame
   lands depends on it.  */
#define WINDOW(insn, reg)						\
  asm volatile ("mov %%rsp, %[save]\n\t"				\
		"sub $128, %%rsp\n\t"					\
		"and $-64, %%rsp\n\t"					\
		"sub %[offset], %%rsp\n\t"				\
		".irp r," REGS "\n\t"					\
		insn " \\r*32(%[from]), %%" reg "\\r\n\t"		\
		".endr\n\t"						\
		"movl $1, %[ready]\n"					\
		"0:\n\t"						\
		"pause\n\t"						\
		"cmpl $0, %[done]\n\t"					\
		"je 0b\n\t"						\
		".irp r," REGS "\n\t"					\
		insn " %%" reg "\\r, \\r*32(%[to])\n\t"			\
		".endr\n\t"						\
		"mov %[save], %%rsp"					\
		: [save] "=&r" (save), [ready] "=m" (ready[level])	\
		: [from] "r" (want[level]), [to] "r" (got[level]),	\
		  [offset] "r" (stack_offset), [done] "m" (done[level])	\
		: "cc", "memory", XMM_CLOBBERS)

static __attribute__ ((noinline)) void
window (int level)
{
  unsigned long save;

  set_control (level);
  if (avx)
    WINDOW ("vmovdqu", "ymm");
  else
    WINDOW ("movdqu", "xmm");
  asm volatile ("stmxcsr %0\n\tfnstcw %1"
		: "=m" (got_mxcsr[level]), "=m" (got_cw[level]));
}

/* Leave nothing of the interrupted values in the registers.  */
static void
clobber (void)
{
#define LOAD(insn, reg)							\
  asm volatile (".irp r," REGS "\n\t"					\
		insn " \\r*32(%0), %%" reg "\\r\n\t"			\
		".endr"							\
		: : "r" (scratch) : XMM_CLOBBERS)
  set_control (HANDLER);
  if (avx)
    LOAD ("vmovdqu", "ymm");
  else
    LOAD ("movdqu", "xmm");
}

static void
handler (int sig)
{
  int level = mode == NESTED && sig == SIGUSR2;

  if (mode == NESTED && sig == SIGUSR1)
    window (1);
  if (mode == PENDING && sig == SIGUSR1)
    {
      /* SIGUSR2 is blocked here; return once it is pending.  */
      first_runs = 1;
      while (!second_sent)
	usleep (1000);
      clobber ();
      return;
    }
  clobber ();
  done[level] = 1;
}

/* Send SIG to the window thread once its registers are loaded.  */
struct sender
{
  int level, sig;
};

static void *
send_signal (void *arg)
{
  const struct sender *s = arg;

  /* Sleep rather than yield: the window thread spins, and on one processor
     a thread which yields can wait long to run again.  */
  while (!ready[s->level])
    usleep (1000);
  TEST_COMPARE (pthread_kill (window_thread, s->sig), 0);
  if (mode == PENDING)
    {
      while (!first_runs)
	usleep (1000);
      TEST_COMPARE (pthread_kill (window_thread, SIGUSR2), 0);
      second_sent = 1;
    }
  return NULL;
}

static void
check_window (int level)
{
  size_t width = avx ? 32 : 16;
  int changed = 0, reg = -1, byte = -1;

  for (int r = 0; r < NREGS; r++)
    for (size_t b = 0; b < width; b++)
      if (got[level][r][b] != want[level][r][b])
	{
	  changed++;
	  if (reg < 0)
	    reg = r, byte = b;
	}
  if (changed != 0)
    printf ("info: %s, level %d, sp %% 64 = %lu: %d register bytes changed,"
	    " first register %d byte %d (now %#x)\n", mode_names[mode], level,
	    (64 - stack_offset) % 64, changed, reg, byte,
	    got[level][reg][byte]);
  TEST_VERIFY (changed == 0);
  TEST_COMPARE (got_mxcsr[level] & 0xffc0, mxcsr_of[level]);
  TEST_COMPARE (got_cw[level], cw_of[level]);
}

static void
set_handler (int sig, void (*function) (int), int flags, int blocked)
{
  struct sigaction act = { .sa_handler = function, .sa_flags = flags };

  sigemptyset (&act.sa_mask);
  if (blocked != 0)
    sigaddset (&act.sa_mask, blocked);
  xsigaction (sig, &act, NULL);
}

static void
check_registers (enum mode m, unsigned long offset)
{
  struct sender senders[2] = { { 0, SIGUSR1 }, { 1, SIGUSR2 } };
  int flags = m == ALTERNATE_STACK || m == NESTED ? SA_ONSTACK : 0;
  int count = m == NESTED ? 2 : 1;
  pthread_t threads[2];

  mode = m;
  stack_offset = offset;
  set_handler (SIGUSR1, handler, flags, m == PENDING ? SIGUSR2 : 0);
  set_handler (SIGUSR2, handler, flags, 0);
  for (int i = 0; i < 2; i++)
    ready[i] = done[i] = 0;
  first_runs = second_sent = 0;
  memset (got, 0, sizeof got);
  for (int i = 0; i < count; i++)
    threads[i] = xpthread_create (NULL, send_signal, &senders[i]);
  window (0);
  for (int i = 0; i < count; i++)
    {
      xpthread_join (threads[i]);
      check_window (i);
    }
  set_control (DEFAULT);
}

static void
faulted (int sig)
{
  _exit (EXIT_FAULTED);
}

static void
alarmed (int sig)
{
  done[0] = 1;
}

/* The interrupted code has its stack pointer right above a page it may not
   write (PROT is that page's protection).  The return from the handler has to
   raise SIGSEGV, and must not do so with the signal state locked.  */
static void
check_stack_end (int prot)
{
  pid_t pid = xfork ();
  if (pid == 0)
    {
      size_t page = sysconf (_SC_PAGESIZE);
      char *area = xmmap (NULL, 2 * page, PROT_READ | PROT_WRITE,
			  MAP_PRIVATE | MAP_ANONYMOUS, -1);
      /* The 128 bytes of the red zone, and 16 more.  */
      char *sp = area + page + 128 + 16;
      struct itimerval once = { .it_value = { 0, 20000 } };
      stack_t altstack = { .ss_size = ALTSTACK_SIZE };
      unsigned long save;

      altstack.ss_sp = xmmap (NULL, ALTSTACK_SIZE, PROT_READ | PROT_WRITE,
			      MAP_PRIVATE | MAP_ANONYMOUS, -1);
      TEST_COMPARE (sigaltstack (&altstack, NULL), 0);
      xmprotect (area, page, prot);
      set_handler (SIGSEGV, faulted, SA_ONSTACK, 0);
      set_handler (SIGALRM, alarmed, SA_ONSTACK, 0);
      done[0] = 0;
      TEST_COMPARE (setitimer (ITIMER_REAL, &once, NULL), 0);
      asm volatile ("mov %%rsp, %0\n\t"
		    "mov %1, %%rsp\n"
		    "0:\n\t"
		    "pause\n\t"
		    "cmpl $0, %2\n\t"
		    "je 0b\n\t"
		    "mov %0, %%rsp"
		    : "=&r" (save) : "r" (sp), "m" (done[0]) : "cc", "memory");
      /* The handler returned and nothing faulted.  */
      _exit (EXIT_FAILURE);
    }

  int status;
  xwaitpid (pid, &status, 0);
  TEST_VERIFY (WIFEXITED (status));
  TEST_COMPARE (WEXITSTATUS (status), EXIT_FAULTED);
}

static int
do_test (void)
{
  stack_t altstack = { .ss_size = ALTSTACK_SIZE };

  avx = CPU_FEATURE_ACTIVE (AVX);
  printf ("info: checking %d %s registers\n", NREGS, avx ? "ymm" : "xmm");
  for (int level = 0; level < 2; level++)
    for (int r = 0; r < NREGS; r++)
      memset (want[level][r], 0x40 * (level + 1) + r + 1, 32);
  for (int r = 0; r < NREGS; r++)
    memset (scratch[r], 0xc0 + r + 1, 32);

  altstack.ss_sp = xmmap (NULL, ALTSTACK_SIZE, PROT_READ | PROT_WRITE,
			  MAP_PRIVATE | MAP_ANONYMOUS, -1);
  TEST_COMPARE (sigaltstack (&altstack, NULL), 0);
  window_thread = pthread_self ();

  for (enum mode m = 0; m < MODES; m++)
    for (unsigned long offset = 0; offset < 64; offset += 8)
      check_registers (m, offset);

  check_stack_end (PROT_NONE);
  check_stack_end (PROT_READ);
  return 0;
}

#include <support/test-driver.c>
