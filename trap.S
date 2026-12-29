/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */
#include "exec/ctx_offsets.h"

    .section .text
    .globl  trap_handler
    .align  6
trap_handler:
    /* Preserve ca0 with a capability store before loading the context base.
     * Extended scratch CSR reads can return only an address in integer mode. */
    cincoffset csp, csp, -16
    csc ca0, 0(csp)
    cspecialr ca0, mscratchc

    csc     cra, CTX_RA(ca0)
    csc     cgp, CTX_GP(ca0)
    csc     ctp, CTX_TP(ca0)
    csc     ct0, CTX_T0(ca0)
    csc     ct1, CTX_T1(ca0)
    csc     ct2, CTX_T2(ca0)
    csc     cs0, CTX_S0(ca0)
    csc     cs1, CTX_S1(ca0)
    csc     ca1, CTX_A1(ca0)
    csc     ca2, CTX_A2(ca0)
    csc     ca3, CTX_A3(ca0)
    csc     ca4, CTX_A4(ca0)
    csc     ca5, CTX_A5(ca0)
    csc     ca6, CTX_A6(ca0)
    csc     ca7, CTX_A7(ca0)
    csc     cs2, CTX_S2(ca0)
    csc     cs3, CTX_S3(ca0)
    csc     cs4, CTX_S4(ca0)
    csc     cs5, CTX_S5(ca0)
    csc     cs6, CTX_S6(ca0)
    csc     cs7, CTX_S7(ca0)
    csc     cs8, CTX_S8(ca0)
    csc     cs9, CTX_S9(ca0)
    csc     cs10, CTX_S10(ca0)
    csc     cs11, CTX_S11(ca0)
    csc     ct3, CTX_T3(ca0)
    csc     ct4, CTX_T4(ca0)
    csc     ct5, CTX_T5(ca0)
    csc     ct6, CTX_T6(ca0)

    clc     ct0, 0(csp)
    csc     ct0, CTX_A0(ca0)
    cincoffset csp, csp, 16
    csc     csp, CTX_SP(ca0)
    clgc    ct0, KernelCodeRoot
    clc     ct0, 0(ct0)
    csc     ct0, CTX_PC(ca0)
    csrr    t0, mepc
    sd      t0, CTX_MEPC(ca0)
    csrr    t0, mstatus
    sd      t0, CTX_MSTATUS(ca0)

    /* Integer capability registers are already saved. Floating-point state
     * belongs to the interrupted task whenever mstatus.FS is enabled. */
    ld      t0, CTX_MSTATUS(ca0)
    li      t1, 0x6000
    and     t0, t0, t1
    beqz    t0, .Lfp_saved
    fsd     f0, CTX_FP+0(ca0)
    fsd     f1, CTX_FP+8(ca0)
    fsd     f2, CTX_FP+16(ca0)
    fsd     f3, CTX_FP+24(ca0)
    fsd     f4, CTX_FP+32(ca0)
    fsd     f5, CTX_FP+40(ca0)
    fsd     f6, CTX_FP+48(ca0)
    fsd     f7, CTX_FP+56(ca0)
    fsd     f8, CTX_FP+64(ca0)
    fsd     f9, CTX_FP+72(ca0)
    fsd     f10, CTX_FP+80(ca0)
    fsd     f11, CTX_FP+88(ca0)
    fsd     f12, CTX_FP+96(ca0)
    fsd     f13, CTX_FP+104(ca0)
    fsd     f14, CTX_FP+112(ca0)
    fsd     f15, CTX_FP+120(ca0)
    fsd     f16, CTX_FP+128(ca0)
    fsd     f17, CTX_FP+136(ca0)
    fsd     f18, CTX_FP+144(ca0)
    fsd     f19, CTX_FP+152(ca0)
    fsd     f20, CTX_FP+160(ca0)
    fsd     f21, CTX_FP+168(ca0)
    fsd     f22, CTX_FP+176(ca0)
    fsd     f23, CTX_FP+184(ca0)
    fsd     f24, CTX_FP+192(ca0)
    fsd     f25, CTX_FP+200(ca0)
    fsd     f26, CTX_FP+208(ca0)
    fsd     f27, CTX_FP+216(ca0)
    fsd     f28, CTX_FP+224(ca0)
    fsd     f29, CTX_FP+232(ca0)
    fsd     f30, CTX_FP+240(ca0)
    fsd     f31, CTX_FP+248(ca0)
    frcsr   t0
    sd      t0, CTX_FCSR(ca0)
.Lfp_saved:
    cincoffset csp,csp,-16
    csc ca0,0(csp)
    cllc ct0, ExecLatencyTrapEnter
    cjalr cra, ct0
    clc ca0,0(csp)
    cincoffset csp,csp,16

    csrr    t0, mcause
    bltz    t0, .Lirq
    li      t1, 11
    beq     t0, t1, .Lecall
    j       .Lfatal

.Lirq:
    slli    t1, t0, 1
    srli    t1, t1, 1
    li      t2, 7
    beq     t1, t2, .Ltimer_irq
    li      t2, 11
    beq t1,t2,.Lexternal_irq
    li      t2, 3
    bne     t1, t2, .Lfatal
    cllc    ct0, clear_software_interrupt
    cjalr   cra, ct0
    j       .Lschedule

.Lexternal_irq:
    cllc ct0, VirtioInputExternalInterrupt
    cjalr cra, ct0
    cllc ct0,ExecScheduleIRQ
    cjalr cra,ct0
    j .Lrestore

.Ltimer_irq:
    cllc    ct0, reset_timer
    cjalr   cra, ct0

.Lschedule:
#ifdef EXEC_FPU_TEST_CLOBBER
    /* Test kernel: mimic floating-point use by an interrupt/scheduler so the
     * register-preservation regression fails if either save or restore breaks. */
    csrr t0,mstatus
    li t1,0x6000
    and t0,t0,t1
    beqz t0,.Lfp_test_clobbered
    fmv.d.x f0,zero
    fmv.d.x f1,zero
    fmv.d.x f2,zero
    fmv.d.x f3,zero
    fmv.d.x f4,zero
    fmv.d.x f5,zero
    fmv.d.x f6,zero
    fmv.d.x f7,zero
    fmv.d.x f8,zero
    fmv.d.x f9,zero
    fmv.d.x f10,zero
    fmv.d.x f11,zero
    fmv.d.x f12,zero
    fmv.d.x f13,zero
    fmv.d.x f14,zero
    fmv.d.x f15,zero
    fmv.d.x f16,zero
    fmv.d.x f17,zero
    fmv.d.x f18,zero
    fmv.d.x f19,zero
    fmv.d.x f20,zero
    fmv.d.x f21,zero
    fmv.d.x f22,zero
    fmv.d.x f23,zero
    fmv.d.x f24,zero
    fmv.d.x f25,zero
    fmv.d.x f26,zero
    fmv.d.x f27,zero
    fmv.d.x f28,zero
    fmv.d.x f29,zero
    fmv.d.x f30,zero
    fmv.d.x f31,zero
    fscsr zero
.Lfp_test_clobbered:
#endif
    cllc    ct0, Schedule
    cjalr   cra, ct0
    j       .Lrestore

.Lecall:
    ld      t0, CTX_MEPC(ca0)
    addi    t0, t0, 4
    sd      t0, CTX_MEPC(ca0)
    /* A contended spinlock yields the vCPU without rescheduling: TCG
     * single-thread switches only on a trap. The marker is the address of
     * capability ca0 ("YEL"); the integer a0 is not saved in the context. */
    ld      t1, CTX_A0(ca0)
    li      t2, 0x5959454c
    beq     t1, t2, .Lrestore
    cllc    ct0, Schedule
    cjalr   cra, ct0
    j       .Lrestore

.Lfatal:
    csrr    a0, mcause
    csrr    a1, mepc
    csrr    a2, mtval
    cllc    ct0, trap_fatal
    cjalr   cra, ct0
1:
    wfi
    j       1b

.Lrestore:
    cllc    ct0, CurrentTaskContext
    cjalr   cra, ct0
    cspecialw mscratchc, ca0

    /* Retirement is safe only after leaving the outgoing task's stack.
     * Save the incoming context on its stack before calling the C hook;
     * all incoming registers/FP state are restored below. */
    clc     csp, CTX_SP(ca0)
    cgettag t0, csp
    beqz    t0, .Lbad_sp
    cincoffset csp, csp, -16
    csc     ca0, 0(csp)
    cllc    ct0, ExecRetireSwitchedTask
    cjalr   cra, ct0
    clc     ca0, 0(csp)
    ld a0, CTX_MSTATUS(ca0)
    cllc ct0, ExecLatencyTrapReturn
    cjalr cra, ct0
    clc ca0, 0(csp)
    cincoffset csp, csp, 16

    clc     ct1, CTX_PC(ca0)
    cgettag t2, ct1
    beqz    t2, .Lbad_pc
    cspecialw mepcc, ct1
    ld      t0, CTX_MEPC(ca0)
    csrw    mepc, t0
    ld      t1, CTX_MSTATUS(ca0)
    csrw    mstatus, t1

    li      t0, 0x6000
    and     t0, t0, t1
    beqz    t0, .Lfp_restored
    fld     f0, CTX_FP+0(ca0)
    fld     f1, CTX_FP+8(ca0)
    fld     f2, CTX_FP+16(ca0)
    fld     f3, CTX_FP+24(ca0)
    fld     f4, CTX_FP+32(ca0)
    fld     f5, CTX_FP+40(ca0)
    fld     f6, CTX_FP+48(ca0)
    fld     f7, CTX_FP+56(ca0)
    fld     f8, CTX_FP+64(ca0)
    fld     f9, CTX_FP+72(ca0)
    fld     f10, CTX_FP+80(ca0)
    fld     f11, CTX_FP+88(ca0)
    fld     f12, CTX_FP+96(ca0)
    fld     f13, CTX_FP+104(ca0)
    fld     f14, CTX_FP+112(ca0)
    fld     f15, CTX_FP+120(ca0)
    fld     f16, CTX_FP+128(ca0)
    fld     f17, CTX_FP+136(ca0)
    fld     f18, CTX_FP+144(ca0)
    fld     f19, CTX_FP+152(ca0)
    fld     f20, CTX_FP+160(ca0)
    fld     f21, CTX_FP+168(ca0)
    fld     f22, CTX_FP+176(ca0)
    fld     f23, CTX_FP+184(ca0)
    fld     f24, CTX_FP+192(ca0)
    fld     f25, CTX_FP+200(ca0)
    fld     f26, CTX_FP+208(ca0)
    fld     f27, CTX_FP+216(ca0)
    fld     f28, CTX_FP+224(ca0)
    fld     f29, CTX_FP+232(ca0)
    fld     f30, CTX_FP+240(ca0)
    fld     f31, CTX_FP+248(ca0)
    ld      t0, CTX_FCSR(ca0)
    fscsr   t0
.Lfp_restored:

    clc     cra, CTX_RA(ca0)
    clc     csp, CTX_SP(ca0)
    cgettag t0, csp
    beqz    t0, .Lbad_sp
    clc     cgp, CTX_GP(ca0)
    clc     ctp, CTX_TP(ca0)
    clc     ct0, CTX_T0(ca0)
    clc     ct1, CTX_T1(ca0)
    clc     ct2, CTX_T2(ca0)
    clc     cs0, CTX_S0(ca0)
    clc     cs1, CTX_S1(ca0)
    clc     ca1, CTX_A1(ca0)
    clc     ca2, CTX_A2(ca0)
    clc     ca3, CTX_A3(ca0)
    clc     ca4, CTX_A4(ca0)
    clc     ca5, CTX_A5(ca0)
    clc     ca6, CTX_A6(ca0)
    clc     ca7, CTX_A7(ca0)
    clc     cs2, CTX_S2(ca0)
    clc     cs3, CTX_S3(ca0)
    clc     cs4, CTX_S4(ca0)
    clc     cs5, CTX_S5(ca0)
    clc     cs6, CTX_S6(ca0)
    clc     cs7, CTX_S7(ca0)
    clc     cs8, CTX_S8(ca0)
    clc     cs9, CTX_S9(ca0)
    clc     cs10, CTX_S10(ca0)
    clc     cs11, CTX_S11(ca0)
    clc     ct3, CTX_T3(ca0)
    clc     ct4, CTX_T4(ca0)
    clc     ct5, CTX_T5(ca0)
    clc     ct6, CTX_T6(ca0)
    clc     ca0, CTX_A0(ca0)
    mret

.Lbad_pc:
    li      t0, 0x10000000
    cspecialr ca1, ddc
    csetaddr ca1, ca1, t0
    li      t0, 80
    sb      t0, 0(ca1)
    j       .Lbad_context
.Lbad_sp:
    li      t0, 0x10000000
    cspecialr ca1, ddc
    csetaddr ca1, ca1, t0
    li      t0, 83
    sb      t0, 0(ca1)
.Lbad_context:
    wfi
    j       .Lbad_context

.size trap_handler, . - trap_handler
