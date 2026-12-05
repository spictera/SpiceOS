#include <stddef.h>
#include <setjmp.h>
/* Necessary conditions for this candidate's RISC-V saved-register layout.
 * Passing these assertions alone would not establish a correct longjmp. */
_Static_assert(_Alignof(jmp_buf) >= _Alignof(void *),
    "newlib jmp_buf cannot align saved CHERI capabilities");
_Static_assert(sizeof(jmp_buf) >= 14 * sizeof(void *) + 2 * sizeof(unsigned long) + 12 * sizeof(double),
    "newlib jmp_buf cannot hold its RISC-V register set as capabilities");
int spiceos_runtime_jump_probe(jmp_buf env) { return setjmp(env); }
