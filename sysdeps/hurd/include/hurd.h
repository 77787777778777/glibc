#ifndef	_HURD_H
#include_next <hurd.h>

void _hurd_libc_proc_init (char **argv);

/* Like __USEPORT, but cleans fd on cancel.  */
#define	__USEPORT_CANCEL(which, expr) \
  HURD_PORT_USE_CANCEL (&_hurd_ports[INIT_PORT_##which], (expr))

/* A call to the proc server on our own process port, made again if the port
   has changed under it.  When another thread changes the user, the proc
   server gives the process a new port and destroys the old one: a call made
   on that one fails without having been done.  reauth_proc keeps the cell
   locked until it holds the new port.  EXPR uses `port', returns an error_t
   and is evaluated once more in that case.  */
#define	__HURD_PROC_CALL(use, expr)					      \
  ({									      \
    error_t __proc_err;							      \
    int __proc_again;							      \
    do									      \
      __proc_err = use (PROC, ({					      \
	error_t __e = (expr);						      \
	/* Compare while we still use the old port, so that its name	      \
	   cannot have been given out again.  */			      \
	mach_port_t __proc_used = port;					      \
	__proc_again = ((__e == MACH_SEND_INVALID_DEST			      \
			 || __e == MIG_SERVER_DIED)			      \
			&& use (PROC, port != __proc_used));		      \
	__e;								      \
      }));								      \
    while (__proc_again);						      \
    __proc_err;								      \
  })
#define	__USEPORT_PROC(expr)		__HURD_PROC_CALL (__USEPORT, expr)
#define	__USEPORT_PROC_CANCEL(expr)	__HURD_PROC_CALL (__USEPORT_CANCEL, expr)

#ifndef _ISOMAC
#include <mach/mig_errors.h>

libc_hidden_proto (_hurd_exec_paths)
libc_hidden_proto (_hurd_init)
libc_hidden_proto (_hurd_libc_proc_init)

extern thread_t __hurd_thread_self (void);
libc_hidden_proto (__hurd_thread_self)
#endif
#endif
