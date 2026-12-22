/* Preferred hello-world sample for a legacy RISC-V program in a SpiceOS
 * hybrid compartment. Build with:
 *   clang --target=riscv32-unknown-elf -march=rv32im -mabi=ilp32 \
 *     -ffreestanding -nostdlib -Ttext=0x80000 -Wl,-e,_legacy_start \
 *     libraries/legacy_stub.S tools/legacy_samples/hello_legacy.c -o hello.elf
 */
#include <libraries/legacy_stub.h>

int main(void)
{
	/* Write a greeting through dos.library, then exit(0). */
	static const char greeting[] = "Hello from a legacy RISC-V program!\n";
	long handle = LegacyOpen("SYS:hello.txt", LEGACY_FILE_MODE_CREATE);
	if (handle >= 0)
	{
		LegacyWrite(handle, greeting, sizeof(greeting) - 1);
		LegacyClose(handle);
	}
	LegacyExit(0);
	return 0;
}
