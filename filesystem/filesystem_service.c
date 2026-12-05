#include <devices/platform.serial/uart.h>
#include "../sasos_fs.h"

void uart_puts(const char *text)
{
	SerialWriteText(text);
}

void main(void)
{
	SasosFilesystemService();
}
