#ifndef NEWLIB_ALLOC_HOST_CONTEXT_H
#define NEWLIB_ALLOC_HOST_CONTEXT_H
/* Host algorithm tests model only the error field consumed by the bridge.
 * Native tests use the complete candidate newlib struct _reent. */
struct _reent { int _errno; };
#endif
