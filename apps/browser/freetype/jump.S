/* Keep browser aliases on the same tested purecap jump implementation. */
#define SPICEOS_SETJMP BrowserFTSetjmp
#define SPICEOS_LONGJMP BrowserFTLongjmp
#include "../../../libc/riscv/setjmp.S"
