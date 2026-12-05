#include <devices/platform.serial/uart.h>
#include "filesystem/spice_fs.h"

void uart_puts(const char *text)
{
	SerialWriteText(text);
}

void main(void)
{
	SpiceOSFilesystemService();
}
