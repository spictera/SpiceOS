/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */
.section .filesystem_header, "a"
.balign 16
.globl filesystem_module_header
filesystem_module_header:
	.quad 0x315346534f534153
	.quad 1
	.quad main - __filesystem_image_start
	.quad __filesystem_bss_start - __filesystem_image_start
	.quad __filesystem_bss_start - __filesystem_image_start
	.quad __filesystem_bss_end - __filesystem_bss_start
	.quad __filesystem_cap_reloc_start - __filesystem_image_start
	.quad __filesystem_cap_reloc_end - __filesystem_cap_reloc_start