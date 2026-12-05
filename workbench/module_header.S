.section .workbench_header, "a"
.balign 16
.globl workbench_module_header
workbench_module_header:
	.quad 0x314257534f534153
	.quad 1
	.quad main - __workbench_image_start
	.quad __workbench_file_end - __workbench_image_start
	.quad __workbench_bss_start - __workbench_image_start
	.quad __workbench_bss_end - __workbench_bss_start
	.quad __workbench_cap_reloc_start - __workbench_image_start
	.quad __workbench_cap_reloc_end - __workbench_cap_reloc_start

.section .rodata.desiree_icons, "a"
.balign 16
.globl wb_desiree_icon_pixels
wb_desiree_icon_pixels:
	.incbin "workbench/desiree_icons.argb"
.size wb_desiree_icon_pixels, . - wb_desiree_icon_pixels
