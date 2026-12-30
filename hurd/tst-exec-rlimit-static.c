/* The resource limits of a static program.  The test is the same as
   tst-exec-rlimit.c, linked statically: the static C library fills the int
   array which the exec server passes on, as the shared one does.  */

#include "tst-exec-rlimit.c"
