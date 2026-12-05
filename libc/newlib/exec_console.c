#include "exec_io.h"
#include <stddef.h>
#include <exec/execbase.h>
#include <proto/exec.h>

/* Diagnostics must work without allocating a libc context or descriptor. */

void SpiceOSNewlibDiagnostic(const char *text)
{
	size_t n = 0;
	while(text[n]) n++;
	IORequest_t request = {0};

	if(OpenDevice("serial.device",0,&request,0)) return;

	request.command = IO_CMD_WRITE;
	request.data    = (void *)text;
	request.length  = n;

	DoIO(&request);
	CloseDevice(&request);
}
