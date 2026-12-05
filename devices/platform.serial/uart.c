/* Fixed QEMU virt UART, also usable by boot modules before Exec is ready. */
#include "uart.h"
#include <stdint.h>
void SerialPutChar(char value)
{
	volatile uint8_t *uart=(volatile uint8_t *)__builtin_cheri_address_set(
		__builtin_cheri_global_data_get(),0x10000000);
	*uart=(uint8_t)value;
}
void SerialWriteText(const char *text) { while(*text)SerialPutChar(*text++); }
