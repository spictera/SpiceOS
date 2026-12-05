#include <stddef.h>
#include <stdint.h>

uint32_t ExecCurrentHart(void)
{
	uint32_t hart;
	__asm__ volatile("csrr %0, mhartid" : "=r"(hart));
	return hart;
}

