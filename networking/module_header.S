.section .networking_header, "a"
.balign 16
.quad 0x3154454e4f534153
.quad 1
.quad main - __networking_image_start
.quad __networking_file_end - __networking_image_start
.quad __networking_bss_start - __networking_image_start
.quad __networking_bss_end - __networking_bss_start
.quad __networking_cap_reloc_start - __networking_image_start
.quad __networking_cap_reloc_end - __networking_cap_reloc_start
