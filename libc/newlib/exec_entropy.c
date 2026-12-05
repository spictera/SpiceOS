#include "exec_entropy.h"
#include <devices/virtio.entropy/entropy.h>
#include <errno.h>
#include <exec/execbase.h>
#include <proto/exec.h>
#include <reent.h>

int _getentropy_r(struct _reent *r, void *buffer, size_t length)
{
	if (length > VIRTIO_RNG_MAX_READ) 
	{
		r->_errno = EIO;
		return -1;
	}
	if (!length)
		return 0;

	IORequest_t request = {0};
	if (OpenDevice(VIRTIO_RNG_DRIVER_NAME, 0, &request, 0)) 
	{
		r->_errno = ENODEV;
		return -1;
	}

	request.command = IO_CMD_READ;
	request.data    = buffer;
	request.length  = length;
	int result = DoIO(&request);
	CloseDevice(&request);

	if (result || request.actual != length) 
	{
		r->_errno = result == DEVICE_EINVAL ? EFAULT : EIO;
		return -1;
	}
	return 0;
}
