#include "libc/newlib/exec_alloc.h"
#include <errno.h>
#include <reent.h>

int posix_memalign(void **result, size_t alignment, size_t size)
{
	if (alignment < sizeof(void *) || (alignment & (alignment - 1))) return EINVAL;
	struct _reent *context = __getreent();
	int saved = context->_errno;
	void *data = _memalign_r(context, alignment, size);
	context->_errno = saved;
	if (!data) return ENOMEM;
	*result = data;
	return 0;
}
