/* Keep browser aliases on the same tested purecap jump implementation. */
#define SASOS_SETJMP BrowserFTSetjmp
#define SASOS_LONGJMP BrowserFTLongjmp
#include "../../../libc/riscv/setjmp.S"
