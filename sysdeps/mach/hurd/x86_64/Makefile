ifeq ($(subdir),conform)
# For bug 23090
# (missing SA_NOCLDWAIT)
conformtest-xfail-conds += x86_64-gnu
endif

ifeq ($(subdir),hurd)
tests += tst-sig-redzone tst-sig-xstate
$(objpfx)tst-sig-redzone: $(shared-thread-library)
$(objpfx)tst-sig-xstate: $(shared-thread-library)
endif

ifeq ($(subdir),stdlib)
sysdep_routines += __start_context
endif
