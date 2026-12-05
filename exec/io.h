#ifndef _IO_H
#define _IO_H

#include <exec/types.h>
#include <exec/ports.h>

#define IO_CMD_READ    1
#define IO_CMD_WRITE   2
#define IO_CMD_FLUSH   3
#define IO_CMD_PRESENT 4

typedef struct IORequest 
{
	Message_t message;
	void     *device;
	void     *driver;
	uint16_t  command;
	uint16_t  flags;
	int32_t   error;
	uint64_t  actual;
	uint64_t  length;
	uint64_t  offset;
	void     *data;
} IORequest_t;

#endif
