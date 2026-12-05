/* WASI Preview 1 imports implemented by SPICEOS. Offsets and all wasi32
 * structures use the guest's 32-bit ABI, independently of CHERI pointer size. */
enum {
	WASI_BADF = 8, WASI_FAULT = 21, WASI_INVAL = 28, WASI_IO = 29,
	WASI_MFILE = 33, WASI_NOENT = 44, WASI_NOTCAPABLE = 76,
	WASI_FD_READ = 1u << 1, WASI_FD_SEEK = 1u << 2,
	WASI_FD_TELL = 1u << 5, WASI_FD_WRITE = 1u << 6, WASI_PATH_OPEN = 1u << 13,
};

static bool Store32(wasm_exec_env_t exec, uint32_t offset, uint32_t value)
{
	void *out = GuestBytes(exec,offset,4);
	if (!out) return false;
	memcpy(out,&value,4);
	return true;
}

static void ArgsSizes(wasm_exec_env_t exec, uint64_t *a)
{
	WasmAppContext *app = wasm_runtime_get_user_data(exec);
	a[0] = !app || !Store32(exec,a[0],app->argc) || !Store32(exec,a[1],app->arg_bytes) ? WASI_FAULT : 0;
}

static void ArgsGet(wasm_exec_env_t exec, uint64_t *a)
{
	WasmAppContext *app = wasm_runtime_get_user_data(exec);

	if (!app) 
	{ 
		a[0] = WASI_FAULT; 
		return; 
	}

	uint8_t *offsets = GuestBytes(exec,a[0],4 * app->argc);
	char *text = GuestBytes(exec,a[1],app->arg_bytes);

	if (!offsets || !text) 
	{ 
		a[0] = WASI_FAULT; 
		return; 
	}

	uint32_t at = a[1];
	size_t cursor = 0;
	for (unsigned i = 0; i < app->argc; ++i)
	{
		uint32_t offset = at + cursor;
		memcpy(offsets + 4*i,&offset,4);
		cursor += strlen(app->arguments + cursor) + 1;
	}
	memcpy(text,app->arguments,app->arg_bytes);
	a[0] = 0;
}

static void EnvironSizes(wasm_exec_env_t exec, uint64_t *a)
{
	a[0] = Store32(exec,a[0],0) && Store32(exec,a[1],0) ? 0 : WASI_FAULT;
}

static void EnvironGet(wasm_exec_env_t exec, uint64_t *a)
{
	(void)exec;
	a[0] = 0;
}

static void FdReadWrite(wasm_exec_env_t exec, uint64_t *a, bool write)
{
	WasmAppContext *app = wasm_runtime_get_user_data(exec);
	uint32_t fd = a[0], count = a[2], total = 0;
	void *out = GuestBytes(exec,a[3],4);

	if (!app || !out) { a[0] = WASI_FAULT; return; }
	if (write ? (fd != 1 && fd != 2) : (fd != 0 && (fd < 4 || fd >= 4 + WASI_FILES || !app->files[fd - 4])))
	{
		a[0] = WASI_BADF;
		return;
	}
	if (!write && fd >= 4 && !(app->rights[fd - 4] & WASI_FD_READ))
	{ 
		a[0] = WASI_NOTCAPABLE; 
		return; 
	}
	if (count > 32) 
	{ 
		a[0] = WASI_INVAL; 
		return; 
	}

	const uint8_t *vectors = GuestBytes(exec,a[1],count * 8);

	if (count && !vectors) 
	{ 
		a[0] = WASI_FAULT; 
		return; 
	}

	for (uint32_t i = 0; i < count && app->wasi_io_left; ++i)
	{
		uint32_t offset, length;
		memcpy(&offset,vectors + i*8,4);
		memcpy(&length,vectors + i*8 + 4,4);

		if (!length) continue;

		char *data = GuestBytes(exec,offset,length);

		if (!data) 
		{ 
			a[0] = WASI_FAULT; 
			return; 
		}

		length = LV_MIN(length,app->wasi_io_left);
		app->wasi_io_left -= length;

		if (write)
		{
			for (unsigned j = 0; j < length; )
			{
				char line[128];
				unsigned n = LV_MIN(length - j,sizeof(line) - 1);
				for (unsigned k = 0; k < n; ++k)
				{
					unsigned char c = data[j + k];
					line[k] = (c >= 32 && c != 127) || c == '\n' || c == '\t' ? c : '.';
				}
				line[n] = 0;
				uart_puts(line);
				j += n;
			}
			total += length;
		}
		else
		{
			if (fd == 0) break;

			int64_t got = app->dos->ReadFile(app->files[fd - 4],data,length);

			if (got < 0) 
			{ 
				a[0] = WASI_IO; 
				return; 
			}

			total += (uint32_t)got;
			if (got != length) break;
		}
	}
	memcpy(out,&total,4);
	a[0] = 0;
}

static void FdWrite(wasm_exec_env_t exec, uint64_t *a) 
{ 
	FdReadWrite(exec,a,true); 
}

static void FdRead(wasm_exec_env_t exec, uint64_t *a) 
{ 
	FdReadWrite(exec,a,false); 
}

static const char preopen[] = "/apps/data";

static void PrestatGet(wasm_exec_env_t exec, uint64_t *a)
{
	WasmAppContext *app = wasm_runtime_get_user_data(exec);
	uint32_t result[] = {0,sizeof(preopen) - 1};

	if (!app || !app->preopened || a[0] != 3) 
	{ 
		a[0] = WASI_BADF; 
		return; 
	}

	void *out = GuestBytes(exec,a[1],sizeof(result));

	if (!out) 
	{ 
		a[0] = WASI_FAULT;
		return; 
	}

	memcpy(out,result,sizeof(result));
	a[0] = 0;
}

static void PrestatName(wasm_exec_env_t exec, uint64_t *a)
{
	WasmAppContext *app = wasm_runtime_get_user_data(exec);

	if (!app || !app->preopened || a[0] != 3) 
	{ 
		a[0] = WASI_BADF; 
		return; 
	}
	if (a[2] < sizeof(preopen) - 1) 
	{ 
		a[0] = WASI_INVAL; 
		return; 
	}

	void *out = GuestBytes(exec,a[1],sizeof(preopen) - 1);

	if (!out) 
	{ 
		a[0] = WASI_FAULT; 
		return; 
	}

	memcpy(out,preopen,sizeof(preopen) - 1);
	a[0] = 0;
}

static void FdStat(wasm_exec_env_t exec, uint64_t *a)
{
	WasmAppContext *app = wasm_runtime_get_user_data(exec);
	uint32_t fd = a[0];
	uint8_t kind;
	uint64_t rights, inherit = 0;

	if (fd <= 2) 
	{ 
		kind = 2; 
		rights = fd == 0 ? WASI_FD_READ : WASI_FD_WRITE; 
	}
	else if (app && fd == 3 && app->preopened)
	{
		kind = 3;
		rights = WASI_PATH_OPEN;
		inherit = WASI_FD_READ | WASI_FD_SEEK | WASI_FD_TELL;
	}
	else if (app && fd >= 4 && fd < 4 + WASI_FILES && app->files[fd - 4])
	{
		kind = 4;
		rights = app->rights[fd - 4];
	}
	else 
	{ 
		a[0] = WASI_BADF; 
		return; 
	}

	uint8_t *out = GuestBytes(exec,a[1],24);

	if (!out) 
	{ 
		a[0] = WASI_FAULT; 
		return; 
	}

	memset(out,0,24);
	out[0] = kind;
	memcpy(out + 8,&rights,8);
	memcpy(out + 16,&inherit,8);
	a[0] = 0;
}

static void PathOpen(wasm_exec_env_t exec, uint64_t *a)
{
	WasmAppContext *app = wasm_runtime_get_user_data(exec);
	uint32_t fd = a[0], length = a[3];
	uint64_t allowed = WASI_FD_READ | WASI_FD_SEEK | WASI_FD_TELL;
	a[0] = WASI_NOTCAPABLE;

	if (!app || fd != 3 || !app->preopened || a[1] > 1 || a[4] || a[5] & ~allowed || a[6] || a[7]) return;

	char path[SPICE_FS_MAX_PATH + 1];

	if (!length || length >= sizeof(path) - sizeof(preopen)) return;

	const char *relative = GuestBytes(exec,a[2],length);
	void *out = GuestBytes(exec,a[8],4);

	if (!relative || !out) 
	{ 
		a[0] = WASI_FAULT; 
		return; 
	}

	/* Reject empty, "." and ".." components before DOS resolves the path. */
	unsigned component = 0;
	for (unsigned i = 0; i <= length; ++i)
	{
		if (i != length && relative[i] != '/')
		{
			if ((unsigned char)relative[i] < 32 || relative[i] == ':' ||
				relative[i] == '\\') return;
			continue;
		}
		unsigned size = i - component;
		if (!size || (size == 1 && relative[component] == '.') ||
			(size == 2 && relative[component] == '.' && relative[component+1] == '.')) return;
		component = i + 1;
	}

	memcpy(path,preopen,sizeof(preopen) - 1);
	path[sizeof(preopen) - 1] = '/';
	memcpy(path + sizeof(preopen),relative,length);
	path[sizeof(preopen) + length] = 0;
	unsigned slot;
	for (slot = 0; slot < WASI_FILES && app->files[slot]; ++slot) {}

	if (slot == WASI_FILES) 
	{ 
		a[0] = WASI_MFILE; 
		return; 
	}

	DOSFile_t *file = app->dos->OpenFile(path,DOS_MODE_READ);

	if (!file) 
	{ 
		a[0] = WASI_NOENT; 
		return; 
	}

	app->files[slot] = file;
	app->rights[slot] = a[5];
	uint32_t opened = slot + 4;
	memcpy(out,&opened,4);
	a[0] = 0;
}

static void FdClose(wasm_exec_env_t exec, uint64_t *a)
{
	WasmAppContext *app = wasm_runtime_get_user_data(exec);
	uint32_t fd = a[0];
	a[0] = WASI_BADF;

	if (!app) return;
	if (fd == 3 && app->preopened) 
	{ 
		app->preopened = false; 
		a[0] = 0; 
		return; 
	}
	if (fd < 4 || fd >= 4 + WASI_FILES || !app->files[fd - 4]) return;

	app->dos->CloseFile(app->files[fd - 4]);
	app->files[fd - 4] = NULL;
	a[0] = 0;
}

static void FdPosition(wasm_exec_env_t exec, uint64_t *a, bool seek)
{
	WasmAppContext *app = wasm_runtime_get_user_data(exec);
	uint32_t fd = a[0], whence = seek ? a[2] : 1;
	a[0] = WASI_BADF;

	if (!app || fd < 4 || fd >= 4 + WASI_FILES || !app->files[fd - 4]) return;
	if (!(app->rights[fd - 4] & (seek ? WASI_FD_SEEK : WASI_FD_TELL)))
	{ 
		a[0] = WASI_NOTCAPABLE; 
		return; 
	}
	if (whence > 2) 
	{ 
		a[0] = WASI_INVAL; 
		return; 
	}

	void *out = GuestBytes(exec,seek ? a[3] : a[1],8);

	if (!out) 
	{ 
		a[0] = WASI_FAULT; 
		return; 
	}

	int64_t position = app->dos->SeekFile(app->files[fd - 4],seek ? (int64_t)a[1] : 0,whence);

	if (position < 0) 
	{ 
		a[0] = WASI_IO; 
		return; 
	}

	memcpy(out,&position,8);
	a[0] = 0;
}

static void FdSeek(wasm_exec_env_t exec, uint64_t *a) 
{ 
	FdPosition(exec,a,true); 
}
static void FdTell(wasm_exec_env_t exec, uint64_t *a) 
{ 
	FdPosition(exec,a,false); 
}

static void ClockTime(wasm_exec_env_t exec, uint64_t *a)
{
	if (a[0] != 1) 
	{ 
		a[0] = WASI_INVAL; 
		return; 
	}

	void *out = GuestBytes(exec,a[2],8);

	if (!out) 
	{ 
		a[0] = WASI_FAULT; 
		return; 
	}

	uint64_t ticks;
	__asm__ volatile("rdtime %0" : "=r"(ticks));
	uint64_t nanos = ticks * 100;
	memcpy(out,&nanos,8);
	a[0] = 0;
}

static void ProcExit(wasm_exec_env_t exec, uint64_t *a)
{
	WasmAppContext *app = wasm_runtime_get_user_data(exec);

	if (app) 
	{ 
		app->exited = true; 
		app->exit_status = (uint32_t)a[0]; 
	}

	wasm_runtime_set_exception(wasm_runtime_get_module_inst(exec),"WASI proc_exit");
}

static NativeSymbol wasi_imports[] = {
	{"args_sizes_get", 	ArgsSizes,	"(ii)i",	NULL},
	{"args_get", 		ArgsGet,	"(ii)i",	NULL},
	{"environ_sizes_get", 	EnvironSizes,	"(ii)i",	NULL},
	{"environ_get", 	EnvironGet,	"(ii)i",	NULL},
	{"fd_write", 		FdWrite,	"(iiii)i", 	NULL},
	{"fd_read", 		FdRead,		"(iiii)i", 	NULL},
	{"fd_prestat_get", 	PrestatGet,	"(ii)i", 	NULL},
	{"fd_prestat_dir_name", PrestatName,	"(iii)i", 	NULL},
	{"fd_fdstat_get", 	FdStat,		"(ii)i", 	NULL},
	{"path_open", 		PathOpen,	"(iiiiiIIii)i",	NULL},
	{"fd_close", 		FdClose,	"(i)i",		NULL},
	{"fd_seek", 		FdSeek,		"(iIii)i",	NULL},
	{"fd_tell", 		FdTell,		"(ii)i",	NULL},
	{"clock_time_get", 	ClockTime,	"(iIi)i",	NULL},
	{"proc_exit", 		ProcExit,	"(i)",		NULL},
};
