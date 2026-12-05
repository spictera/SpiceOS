#include <devices/platform.serial/uart.h>
#include "lvgl_backend.h"

void uart_puts(const char *text)
{
	SerialWriteText(text);
}

void main(void)
{
	uart_puts("Workbench: LVGL desktop starting\r\n");
	if (WB_LVGLInitialize() != 0)
	{
		uart_puts("Workbench: display initialization failed\r\n");
		return;
	}
	WB_DesktopCreate();
	uart_puts("Workbench: LVGL initialized\r\n");
	WB_LVGLRun();
}

