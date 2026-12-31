/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */
.section .text.boot
.globl _start
#include <exec/smp_config.h>

/* Reserve exactly the stack space indexed by mhartid below. */
.globl __boot_stack_bytes
.equ __boot_stack_bytes, MAX_HARTS * HART_STACK_SIZE

_start:
    csrr    t0, mhartid
    li      t1, MAX_HARTS
    bgeu    t0, t1, _park
    mv      t6, t0

    cspecialr ca1, ddc
    cspecialr ca5, pcc

    cllc    ct0, _stack_bottom
    cgetaddr t0, ct0
    li      t1, HART_STACK_SIZE
    mul     t1, t6, t1
    add     t0, t0, t1
    li      t1, HART_STACK_SIZE
    add     t1, t0, t1
    csetaddr csp, ca1, t0
    li      t2, HART_STACK_SIZE
    csetbounds csp, csp, t2
    csetaddr csp, csp, t1

    bnez    t6, _secondary_wait

    cllc    ct0, _bss_start
    cgetaddr t0, ct0
    cllc    ct1, _bss_end
    cgetaddr t1, ct1
    csetaddr ca6, ca1, t0
1:
    bgeu    t0, t1, 2f
    csd     zero, 0(ca6)
    cincoffset ca6, ca6, 8
    addi    t0, t0, 8
    j       1b
2:
    cllc    ca0, __start___cap_relocs
    cllc    ca2, __stop___cap_relocs

_cap_loop:
    cgetaddr t0, ca0
    cgetaddr t1, ca2
    bgeu    t0, t1, _cap_done

    cld     t2, 0(ca0)
    cld     t3, 8(ca0)
    cld     t4, 16(ca0)
    cld     t5, 24(ca0)
    cld     t6, 32(ca0)
    srli    t0, t6, 62
    bnez    t0, _cap_code

    csetaddr ca3, ca1, t3
    beqz    t5, _cap_fin
    csetbounds ca3, ca3, t5
    j       _cap_fin
_cap_code:
    csetaddr ca3, ca5, t3
_cap_fin:
    cincoffset ca3, ca3, t4
    csetaddr ca4, ca1, t2
    csc     ca3, 0(ca4)
    cincoffset ca0, ca0, 40
    j       _cap_loop

_cap_done:
    clgc    ca0, KernelCodeRoot
    csc     ca5, 0(ca0)
    fence   rw, ow
    li      t0, 1
    li      t1, MAX_HARTS
    li      t2, 1
_release_harts:
    bgeu    t2, t1, _start_kernel
    li      t3, CLINT_MSIP
    slli    t4, t2, 2
    add     t3, t3, t4
    csetaddr ca0, ca1, t3
    sw      t0, 0(ca0)
    addi    t2, t2, 1
    j       _release_harts

_start_kernel:
    .extern ExecLibrary
    clgc    ct0, ExecLibrary
    cmove   cgp, ct0
    cllc    ct0, kmain
    cjalr   cra, ct0

_secondary_wait:
    /* Let MSIP wake WFI, but defer traps until the idle context is ready. */
    csrci   mstatus, 8
    csrsi   mie, 8
    li      t0, CLINT_MSIP
    slli    t1, t6, 2
    add     t0, t0, t1
    csetaddr ca0, ca1, t0
1:
    lw      t0, 0(ca0)
    bnez    t0, 2f
    wfi
    j       1b
2:
    fence   ir, rw
    cllc    ct0, secondary_main
    cjalr   cra, ct0

_loop:
    wfi
    j       _loop

_park:
    wfi
    j       _park

.section .filesystem_server, "ax"
.balign 4096
.globl filesystem_service_binary
filesystem_service_binary:
    .incbin "filesystem_service.bin"

.section .networking_server, "ax"
.balign 4096
.incbin "networking_service.bin"
