#define _GNU_SOURCE
#include "exec_startup.h"
#include "exec_io.h"
#include <setjmp.h>
#include <stdlib.h>
#include <stdio.h>
#include <errno.h>
#include <reent.h>
#include <exec/execbase.h>
#include <proto/exec.h>

static unsigned state;
static void *owner;
static jmp_buf return_point;
static int result,quick;

extern void __call_exitprocs(int,void *);
extern void (*__init_array_start[])(void) __attribute__((weak));
extern void (*__init_array_end[])(void) __attribute__((weak));
extern void (*__fini_array_start[])(void) __attribute__((weak));
extern void (*__fini_array_end[])(void) __attribute__((weak));

int SpiceOSNewlibRunMain(int argc,char **argv,SpiceOSNewlibMain entry)
{
	if(!entry || argc < 0 || !argv || __atomic_exchange_n(&state,1,__ATOMIC_ACQ_REL)) return -1;
	if(!SpiceOSNewlibTaskInit()) return -1;

	owner = __getreent();

	if(!setjmp(return_point))
	{
		if(__init_array_start && __init_array_end)
			for(void (**p)(void)=__init_array_start;p<__init_array_end;p++)
				(*p)();

		result = entry(argc,argv);
	}

	if(!quick)
	{
		__call_exitprocs(result,NULL);
		if(__fini_array_start && __fini_array_end)
			for(void (**p)(void)=__fini_array_end;p > __fini_array_start;)
				(*--p)();

		/* FILE objects are image-global in this candidate. This boundary is
		 * image shutdown, after all application workers have finished. */

		fcloseall();
	}

	SpiceOSNewlibTaskFini();
	owner = NULL;
	__atomic_store_n(&state,2,__ATOMIC_RELEASE);

	return result;
}

static _Noreturn void Finish(int status,int immediate)
{
	if(__atomic_load_n(&state,__ATOMIC_ACQUIRE) == 1 && owner == __getreent())
	{
		result = status;
		quick = immediate;
		longjmp(return_point,1);
	}

	SpiceOSNewlibDiagnostic("newlib: exit outside application main task\r\n");
	for(;;)__asm__ volatile("wfi");
}

_Noreturn void exit(int status)
{
	Finish(status,0);
}

_Noreturn void _Exit(int status)
{
	Finish(status,1);
}

_Noreturn void _exit(int status)
{
	Finish(status,1);
}

int _kill_r(struct _reent *r,int pid,int signal)
{
	(void)pid;
	(void)signal;
	r->_errno = ENOSYS;

	return -1;
}

int _getpid_r(struct _reent *r)
{
	r->_errno = ENOSYS;
	return -1;
}
