/* QEMU regression fixtures for the instruction limit and WASI data preopen. */
#include <stdint.h>

#ifdef TEST_LOOP
	void _start(void)
	{
		for (;;) __asm__ volatile("" ::: "memory");
	}
#else
	#define WASI(name) __attribute__((import_module("wasi_snapshot_preview1"), import_name(#name)))

	typedef struct { void *base; uint32_t length; } Iov;
	WASI(args_sizes_get) int args_sizes_get(uint32_t *,uint32_t *);
	WASI(args_get) int args_get(char **,char *);
	WASI(path_open) int path_open(int,int,const char *,uint32_t,int,uint64_t,uint64_t,int,uint32_t *);
	WASI(fd_read) int fd_read(uint32_t,const Iov *,uint32_t,uint32_t *);
	WASI(fd_write) int fd_write(uint32_t,const Iov *,uint32_t,uint32_t *);
	WASI(fd_close) int fd_close(uint32_t);

void _start(void)
{
	uint32_t argc, size, fd, count;
	char *args[2], text[40], asset[4];

	if (args_sizes_get(&argc,&size) || argc < 1 || argc > 2 || size > sizeof(text) ||
		args_get(args,text) || args[0] != text || text[0] != '/') __builtin_trap();

	int from_cli = argc == 2;

	if (from_cli && (args[1] < text || args[1] + 6 > text + size ||
		args[1][0] != 't' || args[1][1] != 'o' || args[1][2] != 'k' ||
		args[1][3] != 'e' || args[1][4] != 'n' || args[1][5])) __builtin_trap();
	if (path_open(3,0,"../note",7,0,2,0,0,&fd) != 76) __builtin_trap();
	if (path_open(3,0,"note",4,0,2,0,0,&fd)) __builtin_trap();

	Iov input = {asset,sizeof(asset)};

	if (fd_read(fd,&input,1,&count) || count != sizeof(asset) ||
		asset[0] != 'S' || asset[3] != 'S' || fd_close(fd)) __builtin_trap();

	unsigned previous = __builtin_wasm_memory_grow(0,1);

	if (previous == UINT32_MAX) __builtin_trap();

	volatile unsigned char *grown = (void *)(uintptr_t)(previous * 65536u);

	if (grown[0] != 0) __builtin_trap();

	grown[0] = 77;

	if (grown[0] != 77) __builtin_trap();

	static char success[] = "WASI fixture passed\n";
	static char cli_success[] = "WASI CLI argument verified\n";
	Iov output = from_cli ? (Iov){cli_success,sizeof(cli_success) - 1} : (Iov){success,sizeof(success) - 1};

	if (fd_write(1,&output,1,&count) || count != output.length) __builtin_trap();
}
#endif
