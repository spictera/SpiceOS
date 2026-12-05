/* Fixed-width formats work; capability integer formats must fail closed until
 * the corresponding printf/scanf varargs engine is implemented and tested. */
#include <inttypes.h>
#ifdef PRIdPTR
#error Experimental foundation must not advertise unsupported capability formats
#endif
#ifdef SCNdPTR
#error Experimental foundation must not advertise unsupported capability scanning
#endif
const char *spiceos_runtime_fixed_width_formats = PRId64 PRIu32;
_Static_assert(sizeof(intptr_t) == 16, "do not narrow capability integers");
