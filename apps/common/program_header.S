.section .app_header,"a"
.balign 16
.quad 0x315050414f534153
.quad 1
.quad __app_start
.quad __app_file_end - __app_start
.quad __app_memory_end - __app_start
.quad app_main - __app_start
.quad __app_reloc_start - __app_start
.quad __app_reloc_end - __app_reloc_start
