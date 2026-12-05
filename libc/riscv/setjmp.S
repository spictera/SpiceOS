/* SPICEOS machine-mode purecap nonlocal jumps.
 * Callee-saved capability registers occupy 14 x 16 bytes. The FP-enabled
 * word and FCSR occupy 16 bytes, followed by 12 x 8-byte FP registers.
 * This implementation reads mstatus: it is for current SPICEOS M-mode tasks,
 * not a user-mode RISC-V ABI. The compiler must know setjmp returns twice. */
#ifndef SPICEOS_SETJMP
#define SPICEOS_SETJMP setjmp
#endif
#ifndef SPICEOS_LONGJMP
#define SPICEOS_LONGJMP longjmp
#endif
.text
.balign 16
.global SPICEOS_SETJMP
.type SPICEOS_SETJMP,@function
SPICEOS_SETJMP:
 csc cra, 0(ca0)
 csc csp, 16(ca0)
 csc cs0, 32(ca0)
 csc cs1, 48(ca0)
 csc cs2, 64(ca0)
 csc cs3, 80(ca0)
 csc cs4, 96(ca0)
 csc cs5, 112(ca0)
 csc cs6, 128(ca0)
 csc cs7, 144(ca0)
 csc cs8, 160(ca0)
 csc cs9, 176(ca0)
 csc cs10, 192(ca0)
 csc cs11, 208(ca0)
 # SPICEOS tasks can have the floating-point unit disabled. Only save FP
 # state when the current task actually has it enabled.
 csrr t0,mstatus
 li t1,0x6000
 and t0,t0,t1
 sd t0,224(ca0)
 beqz t0,2f
 frcsr t0
 sd t0,232(ca0)
 fsd fs0,240(ca0)
 fsd fs1,248(ca0)
 fsd fs2,256(ca0)
 fsd fs3,264(ca0)
 fsd fs4,272(ca0)
 fsd fs5,280(ca0)
 fsd fs6,288(ca0)
 fsd fs7,296(ca0)
 fsd fs8,304(ca0)
 fsd fs9,312(ca0)
 fsd fs10,320(ca0)
 fsd fs11,328(ca0)
2:
 li a0,0
 cret
.size SPICEOS_SETJMP, .-SPICEOS_SETJMP
.global SPICEOS_LONGJMP
.type SPICEOS_LONGJMP,@function
SPICEOS_LONGJMP:
 clc cra, 0(ca0)
 clc csp, 16(ca0)
 clc cs0, 32(ca0)
 clc cs1, 48(ca0)
 clc cs2, 64(ca0)
 clc cs3, 80(ca0)
 clc cs4, 96(ca0)
 clc cs5, 112(ca0)
 clc cs6, 128(ca0)
 clc cs7, 144(ca0)
 clc cs8, 160(ca0)
 clc cs9, 176(ca0)
 clc cs10, 192(ca0)
 clc cs11, 208(ca0)
 ld t0,224(ca0)
 beqz t0,3f
 fld fs0,240(ca0)
 fld fs1,248(ca0)
 fld fs2,256(ca0)
 fld fs3,264(ca0)
 fld fs4,272(ca0)
 fld fs5,280(ca0)
 fld fs6,288(ca0)
 fld fs7,296(ca0)
 fld fs8,304(ca0)
 fld fs9,312(ca0)
 fld fs10,320(ca0)
 fld fs11,328(ca0)
 ld t0,232(ca0)
 fscsr t0
3:
 mv a0,a1
 bnez a0,1f
 li a0,1
1:
 cret

.size SPICEOS_LONGJMP, .-SPICEOS_LONGJMP
.section .note.GNU-stack,"",@progbits
