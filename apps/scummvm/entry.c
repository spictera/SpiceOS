#include "libc/newlib/exec_startup.h"
#include <stdio.h>
#include <string.h>
#include <time.h>

extern int scummvm_port_main(int argc, char **argv);

static int Probe(int argc, char **argv)
{
	if ((argc == 2 && (!strcmp(argv[1],"--version") || !strcmp(argv[1],"--list-engines"))) ||
		(argc == 3 && !strcmp(argv[1],"--detect") && !strncmp(argv[2],"--path=",7) && argv[2][7]))
		return scummvm_port_main(argc,argv);
	puts("ScummVM probe: use --detect --path=/Lure, --version, or --list-engines.");
	return 1;
}

int app_main(int argc, char **argv)
{
	return SpiceOSNewlibRunMain(argc,argv,Probe);
}

/* The upstream null backend uses usleep. SPICEOS supplies nanosleep. */
int usleep(unsigned int microseconds)
{
	struct timespec delay = {
		.tv_sec  = microseconds / 1000000,
		.tv_nsec = (long)(microseconds % 1000000) * 1000,
	};
	return nanosleep(&delay, 0);
}
