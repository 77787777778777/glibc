/* The same test as tst-origin-env.c, linked statically.  A static program
   has no dynamic linker that reads LD_ORIGIN_PATH: the C library takes the
   variable out of its environment in its start-up (init-first.c).  There is
   no $ORIGIN part here.  */

#define STATIC_TEST 1
#include "tst-origin-env.c"
