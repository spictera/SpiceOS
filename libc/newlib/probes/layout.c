/* Measure independent layouts even when stdint.h blocks the full header probe. */
#include <stddef.h>
#include <stdio.h>
#include <sys/types.h>
#include <time.h>
#include <stdarg.h>
#include <reent.h>
/* off_t is measured separately: an upstream 32-bit default needs a port choice. */
struct RuntimeAbiSizes {
    unsigned pointer_bytes, address_bytes, size_bytes, time_bytes, offset_bytes;
    unsigned reent_bytes, file_bytes, varargs_bytes;
};
const struct RuntimeAbiSizes spiceos_runtime_abi_sizes = {
    sizeof(void *), sizeof(__PTRADDR_TYPE__), sizeof(size_t), sizeof(time_t),
    sizeof(off_t), sizeof(struct _reent), sizeof(FILE), sizeof(va_list)
};

/* Compile pointer varargs using the candidate va_list definition. */
void *spiceos_runtime_varargs_probe(unsigned count, ...)
{
    va_list args;
    va_start(args, count);
    void *result = count ? va_arg(args, void *) : NULL;
    va_end(args);
    return result;
}
