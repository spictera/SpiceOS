/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */
#include <stdint.h>
#include <exec/types.h>
#include <exec/internal.h>

extern void uart_puts(const char *s);

static void put_hex(uint64_t v)
{
	static const char digits[] = "0123456789abcdef";
	char s[19];
	s[0] = '0'; s[1] = 'x';
	for (int i = 0; i < 16; i++)
		s[2 + i] = digits[(v >> (60 - 4 * i)) & 15];
	s[18] = 0;
	uart_puts(s);
}

static void put_capability(const char *label, const void *capability)
{
	uart_puts(label);
	put_hex(__builtin_cheri_address_get(capability));
	uart_puts(" base=");
	put_hex(__builtin_cheri_base_get(capability));
	uart_puts(" length=");
	put_hex(__builtin_cheri_length_get(capability));
	uart_puts(__builtin_cheri_tag_get(capability) ? " tagged" : " untagged");
}

/* Called by trap_handler for anything it does not handle. */
void trap_fatal(uint64_t cause, uint64_t epc, uint64_t tval)
{
	Task_t *task = CurrentTask();
	const char *name = "<kernel>";

	if (task) 
	{
		if (task->tc_Name[0] != '\0') 
		{
			name = task->tc_Name;
		} 
		else if (task->tc_Node.ln_Name) 
		{
			name = task->tc_Node.ln_Name;
		}
	}

	uart_puts("\r\nTRAP  task=");
	uart_puts(name);
	uart_puts("  (hart=");
	put_hex(ExecCurrentHart());
	uart_puts(")  mcause=");
	put_hex(cause);
	uart_puts("  mepc=");
	put_hex(epc);
	uart_puts("  mtval=");
	put_hex(tval);

	if (cause == 0x1c)
		uart_puts("\r\n(CHERI capability exception; mtval encodes the cause and register)");
	if (task) {
		put_capability("\r\n  saved sp=", task->tc_Context.sp);
		put_capability("\r\n  saved ra=", task->tc_Context.ra);
		uart_puts("\r\n  saved mepc=");
		put_hex(task->tc_Context.mepc);
	}
	uart_puts("\r\nhalted\r\n");
}
