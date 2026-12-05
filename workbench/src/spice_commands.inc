/* Shell-local names and search directories are resolved before calling DOS. */
#define SHELL_NAME_LIMIT 24
#define SHELL_TABLE_LIMIT 8

typedef struct {
	char name[SHELL_NAME_LIMIT], value[DOS_MAX_COMMAND_LENGTH + 1];
} ShellBinding;

typedef struct {
	ShellBinding assigns[SHELL_TABLE_LIMIT], aliases[SHELL_TABLE_LIMIT];
	char search[SHELL_TABLE_LIMIT][SPICE_FS_MAX_PATH + 1];
	unsigned search_count;
} ShellConfig;

static void ShellDispatch(ShellConfig *, char *, unsigned);

static char *ShellToken(char **cursor)
{
	char *token = *cursor;
	while (*token == ' ' || *token == '\t') token++;
	char quote = (*token == '\'' || *token == '"') ? *token++ : 0;
	char *end = token;
	while (*end && (quote ? *end != quote : *end != ' ' && *end != '\t')) end++;

	if (quote && (!*end || (end[1] && end[1] != ' ' && end[1] != '\t'))) return NULL;

	*cursor = *end ? end + 1 : end;
	*end = 0;
	return token;
}

static bool ShellEnd(const char *text)
{
	while (*text == ' ' || *text == '\t') text++;
	return !*text;
}

static void ShellNumber(const char *label, uint64_t number)
{
	char text[96];
	lv_snprintf(text, sizeof(text), "%s%llu\n", label, (unsigned long long)number);
	ShellWrite(text);
}

static bool ShellUint(const char *text, uint64_t *number)
{
	if (!text || !*text) return false;
	*number = 0;
	for (; *text; text++)
	{
		if (*text < '0' || *text > '9' || *number > (UINT64_MAX - (*text - '0')) / 10)
			return false;
		*number = *number * 10 + (*text - '0');
	}
	return true;
}

static void ShellError(int result)
{
	if (!result) return;
	if (result == DOS_ECONSENT)
	{
		ShellWrite("Access decision pending. Respond in Workbench, then retry.\n");
		return;
	}
	char line[72];
	lv_snprintf(line, sizeof(line), "Operation failed (DOS error %d).\n", result);
	ShellWrite(line);
}

static bool ShellPath(ShellConfig *config, const char *input, char *output, size_t capacity)
{
	const char *colon = strchr(input, ':');
	const char *base = NULL;
	if (colon && (!strchr(input, '/') || colon < strchr(input, '/')))
	{
		size_t length = (size_t)(colon - input);
		char name[SHELL_NAME_LIMIT];

		if (!length || length >= sizeof(name)) return false;

		for (size_t i = 0; i < length; i++)
			name[i] = input[i] >= 'A' && input[i] <= 'Z' ? input[i] + 'a' - 'A' : input[i];
		name[length] = 0;

		if (!strcmp(name, "sys")) base = "/";

		for (unsigned i = 0; !base && i < SHELL_TABLE_LIMIT; i++)
			if (!strcmp(name, config->assigns[i].name)) base = config->assigns[i].value;

		if (!base) return false;

		input = colon + 1;
		while (*input == '/') input++;
	}
	int size = base ? lv_snprintf(output, capacity, "%s%s%s", base, !strcmp(base, "/") || !*input ? "" : "/", input) :
		lv_snprintf(output, capacity, "%s", input);
	return size >= 0 && (size_t)size < capacity;
}

static bool ShellAbsolute(ShellConfig *config, const char *input, char *output, size_t capacity)
{
	char path[SPICE_FS_MAX_PATH + 1], cwd[SPICE_FS_MAX_PATH + 1];
	if (!ShellPath(config, input, path, sizeof(path))) return false;
	if (path[0] == '/')
	{
		lv_strlcpy(output, path, capacity);
		return strlen(path) < capacity;
	}
	if (dos->GetCurrentDir(cwd, sizeof(cwd)) < 0) return false;

	int count = lv_snprintf(output, capacity, "/%s%s%s", cwd, *cwd ? "/" : "", path);
	return count >= 0 && (size_t)count < capacity;
}

static int ShellCopy(const char *source, const char *target)
{
	int result;
	DOSFile_t *input = dos->OpenFileFlags(source, DOS_OPEN_READ, &result);

	if (!input) return result;

	DOSFile_t *output = dos->OpenFileFlags(target, DOS_OPEN_WRITE | DOS_OPEN_CREATE | DOS_OPEN_EXCL, &result);

	if (!output)
	{
		dos->CloseFile(input);
		return result;
	}

	char buffer[4096];
	int64_t count;
	while ((count = dos->ReadFile(input, buffer, sizeof(buffer))) > 0)
	{
		int64_t written = dos->WriteFile(output, buffer, (uint64_t)count);
		if (written != count)
		{
			result = written < 0 ? (int)written : DOS_EIO;
			break;
		}
	}
	if (count < 0) result = (int)count;

	dos->CloseFile(input);
	int closed = dos->CloseFile(output);

	if (!result) result = closed;
	if (result) dos->DeleteFile(target);

	return result;
}

static void ShellPackageProgress(const char *name, unsigned done, unsigned total)
{
	if (!done)
	{
		ShellWrite(name);
		ShellWrite("\n");
	}
	__atomic_store_n(&ShellCurrent()->package_progress, 1 + done * 100 / total, __ATOMIC_RELEASE);
}

static void ShellPackage(ShellConfig *config, char *args)
{
	char *action = ShellToken(&args);
	char *target = ShellToken(&args);
	char path[SPICE_FS_MAX_PATH + 1];
	int result;
	if (action && target && ShellEnd(args) && ShellIs(action, "uninstall"))
	{
		result = SpiceOSPackageUninstall(dos, target, ShellPackageProgress);
		if (!result) ShellWrite("Package uninstalled.\n");
	}
	else if (action && target && ShellEnd(args) && ShellIs(action, "install") &&
	         ShellAbsolute(config, target, path, sizeof(path)))
	{
		result = SpiceOSPackageInstallFile(dos, path, ShellPackageProgress);
		if (!result) ShellWrite("Package installed.\n");
	}
	else
	{
		ShellWrite("Usage: SPICEPKG INSTALL <package> or SPICEPKG UNINSTALL <id>\n");
		return;
	}
	if (result) ShellError(result);
}

static bool ShellHasFileInfo(void)
{
	if (dos->library.version >= DOS_INFO_LIBRARY_VERSION) return true;

	ShellWrite("This command requires dos.library version 5.\n");
	return false;
}

static void ShellDetails(const char *path)
{
	if (!ShellHasFileInfo()) return;

	SpiceFSMetadata_t meta;
	uint64_t size;
	bool directory;
	int result = dos->Inspect(path, &meta, &size, &directory);

	if (result) { ShellError(result); return; }

	ShellWrite(meta.name);
	ShellWrite(directory ? "/\n" : "\n");

	if (!directory) ShellNumber("Bytes: ", size);

	ShellNumber("Owner: ", meta.owner_id);
	ShellNumber("Group: ", meta.group_id);
	ShellNumber("Group permission mask: ", meta.group_permissions);
	for (unsigned i = 0; i < meta.allowed_user_count; i++)
	{
		ShellNumber("Granted to user: ", meta.allowed_users[i].user_id);
		ShellNumber("  Mask: ", meta.allowed_users[i].permissions);
	}
	for (unsigned i = 0; i < meta.allowed_application_count; i++)
	{
		ShellNumber("Granted to application: ", meta.allowed_applications[i].app_id);
		ShellNumber("  Mask: ", meta.allowed_applications[i].permissions);
	}
	for (unsigned i = 0; i < meta.denied_application_count; i++)
	{
		ShellNumber("Denied to application: ", meta.deny_applications[i].app_id);
		ShellNumber("  Mask: ", meta.deny_applications[i].permissions);
	}
	ShellWrite("SpiceFS does not store file timestamps. Masks use r=1 c=2 w=4 d=8.\n");
}

static bool ShellPermissions(const char *text, uint8_t *permissions)
{
	if (!text || !*text) return false;

	*permissions = 0;

	if (!strcmp(text, "-")) return true;

	for (; *text; text++)
	{
		switch (*text)
		{
			case 'r': case 'R': *permissions |= SPICE_FS_PERM_READ; break;
			case 'c': case 'C': *permissions |= SPICE_FS_PERM_CREATE; break;
			case 'w': case 'W': *permissions |= SPICE_FS_PERM_UPDATE; break;
			case 'd': case 'D': *permissions |= SPICE_FS_PERM_DELETE; break;
			default: return false;
		}
	}
	return true;
}

static void ShellDirectoryAccess(void)
{
	DOSDirectory_t *directory = dos->OpenDir(".");

	if (!directory) { ShellWrite("Cannot open current directory.\n"); return; }

	ShellSession *session = ShellCurrent();
	SpiceFSFileInfo_t entry;
	while (session->output_size < sizeof(session->output) - 256 && dos->ReadDir(directory, &entry) > 0)
		ShellDetails(entry.name);
	dos->CloseDir(directory);
}

static void ShellAccess(ShellConfig *config, const char *command, char *args)
{
	if (!ShellHasFileInfo()) return;

	bool grant = ShellIs(command, "grant"), protect = ShellIs(command, "protect");

	if (grant && ShellEnd(args)) { ShellDirectoryAccess(); return; }

	char *name = ShellToken(&args);
	char path[SPICE_FS_MAX_PATH + 1];
	uint64_t user = 0;
	uint8_t permissions = 0;

	if (!name || !*name || !ShellPath(config, name, path, sizeof(path))) goto usage;
	if (grant && ShellEnd(args)) { ShellDetails(path); return; }
	if (!protect && !ShellUint(ShellToken(&args), &user)) goto usage;
	if ((grant || protect) && !ShellPermissions(ShellToken(&args), &permissions)) goto usage;
	if (!ShellEnd(args)) goto usage;

	ShellError(dos->ChangeAccess(path, protect ? SPICE_FS_PROTECT_GROUP :
		grant ? SPICE_FS_GRANT_USER : SPICE_FS_REVOKE_USER, user, permissions));
	return;

usage:
	ShellWrite("Usage: GRANT <path> [user-id rcwd] | REVOKE <path> <user-id>\n"
		"       PROTECT <path> <group-mask rcwd or ->\n");
}

static void ShellBindingCommand(ShellConfig *config, bool assign, char *args)
{
	ShellBinding *bindings = assign ? config->assigns : config->aliases;
	if (ShellEnd(args))
	{
		if (assign) ShellWrite("SYS: /\n");
		for (unsigned i = 0; i < SHELL_TABLE_LIMIT; i++)
		{
			if (!bindings[i].name[0]) continue;
			ShellWrite(bindings[i].name);
			ShellWrite(" = ");
			ShellWrite(bindings[i].value);
			ShellWrite("\n");
		}
		return;
	}

	char *name = ShellToken(&args);

	if (!name || !*name) goto usage;

	size_t length = strlen(name);

	if (assign && name[length - 1] == ':') name[--length] = 0;
	if (!length || length >= SHELL_NAME_LIMIT || ShellIs(name, "sys")) goto usage;

	for (char *ch = name; *ch; ch++)
	{
		if (*ch >= 'A' && *ch <= 'Z') *ch += 'a' - 'A';
		if (!((*ch >= 'a' && *ch <= 'z') || (*ch >= '0' && *ch <= '9') || *ch == '_')) goto usage;
	}

	char *value = ShellArgument(args);

	if (!*value) goto usage;

	char path[SPICE_FS_MAX_PATH + 1];

	if (assign)
	{
		if (!ShellAbsolute(config, value, path, sizeof(path))) goto usage;
		DOSDirectory_t *dir = dos->OpenDir(path);
		if (!dir) { ShellWrite("Assign target must be an accessible directory.\n"); return; }
		dos->CloseDir(dir);
		value = path;
	}

	ShellBinding *slot = NULL;
	for (unsigned i = 0; i < SHELL_TABLE_LIMIT; i++)
	{
		if (!strcmp(name, bindings[i].name)) { slot = &bindings[i]; break; }
		if (!slot && !bindings[i].name[0]) slot = &bindings[i];
	}

	if (!slot) { ShellWrite("Shell name table is full.\n"); return; }

	lv_strlcpy(slot->name, name, sizeof(slot->name));
	lv_strlcpy(slot->value, value, sizeof(slot->value));
	return;

usage:
	ShellWrite(assign ? "Usage: ASSIGN [name: directory]\n" : "Usage: ALIAS [name command]\n");
}

static void ShellSearchPath(ShellConfig *config, char *args)
{
	if (ShellEnd(args))
	{
		ShellWrite("Current directory\n/System\n");
		for (unsigned i = 0; i < config->search_count; i++)
		{
			ShellWrite(config->search[i]);
			ShellWrite("\n");
		}
		return;
	}
	char *target = ShellToken(&args), *add = ShellToken(&args);
	char path[SPICE_FS_MAX_PATH + 1];
	if (!target || !*target || !add || !ShellIs(add, "add") || !ShellEnd(args) ||
		!ShellAbsolute(config, target, path, sizeof(path)))
	{
		ShellWrite("Usage: PATH [directory ADD]\n");
		return;
	}

	DOSDirectory_t *dir = dos->OpenDir(path);

	if (!dir) { ShellWrite("Search path must be an accessible directory.\n"); return; }

	dos->CloseDir(dir);

	if (config->search_count == SHELL_TABLE_LIMIT) { ShellWrite("Search path is full.\n"); return; }
	lv_strlcpy(config->search[config->search_count++], path, sizeof(path));
}

static void ShellDate(void)
{
	MessagePort_t *port = CreateMsgPort();
	IORequest_t *request = port ? CreateIORequest(port) : NULL;
	uint64_t seconds = 0;
	bool ok = request && OpenDevice("platform.rtc", 0, request, 0) == DEVICE_OK;
	if (ok)
	{
		request->command = IO_CMD_READ;
		request->data = &seconds;
		request->length = sizeof(seconds);
		ok = DoIO(request) == DEVICE_OK && request->actual == sizeof(seconds);
		CloseDevice(request);
	}
	if (request) DeleteIORequest(request);
	if (port) DeleteMsgPort(port);
	if (!ok || seconds >= 253402300800ULL) { ShellWrite("Clock unavailable.\n"); return; }

	unsigned days = (unsigned)(seconds / 86400);
	unsigned year = 1970;
	while (1)
	{
		unsigned count = 365 + (year % 4 == 0 && (year % 100 != 0 || year % 400 == 0));
		if (days < count) break;
		days -= count;
		year++;
	}
	unsigned months[] = {31, 28 + (year % 4 == 0 && (year % 100 != 0 || year % 400 == 0)),
		31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
	unsigned month = 0;
	while (days >= months[month]) days -= months[month++];
	char line[64];
	lv_snprintf(line, sizeof(line), "%04u-%02u-%02u %02u:%02u:%02u UTC\n", year, month + 1,
		days + 1, (unsigned)(seconds / 3600 % 24), (unsigned)(seconds / 60 % 60), (unsigned)(seconds % 60));
	ShellWrite(line);
}

static void ShellScript(ShellConfig *config, const char *path, unsigned depth)
{
	DOSFile_t *file = dos->OpenFile(path, DOS_MODE_READ);

	if (!file) { ShellWrite("Cannot open script.\n"); return; }

	char data[512], line[DOS_MAX_COMMAND_LENGTH + 1];
	size_t used = 0;
	unsigned lines = 0;
	int64_t count;
	ShellSession *session = ShellCurrent();
	while ((count = dos->ReadFile(file, data, sizeof(data))) > 0)
	{
		for (int64_t i = 0; i < count; i++)
		{
			if (__atomic_load_n(&session->interrupted, __ATOMIC_ACQUIRE) || session->ui_action != SHELL_UI_NONE)
			{
				dos->CloseFile(file);
				if (__atomic_load_n(&session->interrupted, __ATOMIC_ACQUIRE)) ShellWrite("Script interrupted.\n");
				return;
			}
			char ch = data[i];
			if (ch == '\r') continue;
			if (ch == '\n')
			{
				line[used] = 0;
				ShellDispatch(config, line, depth + 1);
				used = 0;
				if (++lines < 128) continue;
			}
			else if (ch && used < sizeof(line) - 1)
			{
				line[used++] = ch;
				continue;
			}
			dos->CloseFile(file);
			ShellWrite("Script reached its line or command limit.\n");
			return;
		}
	}
	dos->CloseFile(file);

	if (count < 0) ShellError((int)count);
	else if (used)
	{
		line[used] = 0;
		ShellDispatch(config, line, depth + 1);
	}
}

typedef struct {
	Task_t task;
	_Alignas(16) uint8_t stack[65536];
	int (*entry)(int, char **);
	char args[DOS_MAX_COMMAND_LENGTH + 1];
	char program[SPICE_FS_MAX_PATH + 1];
	char *argv[DOS_MAX_ARGUMENTS + 1];
	int argc;
	volatile uint32_t state;
} ShellJob;

enum { SHELL_JOB_COUNT = 3, SHELL_JOB_ACTIVE = 1, SHELL_JOB_DONE = 2 };
static ShellJob shell_jobs[SHELL_JOB_COUNT];

static void ShellRunEntry(void)
{
	Task_t *task = GetCurrentTask();
	for (unsigned i = 0; i < SHELL_JOB_COUNT; i++)
	{
		ShellJob *job = &shell_jobs[i];
		if (&job->task != task) continue;
		job->entry(job->argc, job->argv);
		__atomic_store_n(&job->state, SHELL_JOB_DONE, __ATOMIC_RELEASE);
		return;
	}
}

static void *ShellLoadProgram(ShellConfig *config, const char *name, char *full, size_t capacity)
{
	ProgramLibrary_t *program = (ProgramLibrary_t *)OpenLibrary(PROGRAM_LIBRARY_NAME, PROGRAM_LIBRARY_VERSION);

	if (!program) return NULL;

	int error;
	void *entry = NULL;

	if (ShellAbsolute(config, name, full, capacity)) entry = program->Load(full, &error);
	if (!entry && !strchr(name, '/') && !strchr(name, ':'))
	{
		for (unsigned i = 0; !entry && i <= config->search_count; i++)
		{
			const char *directory = i ? config->search[i - 1] : "/System";
			int length = lv_snprintf(full, capacity, "%s/%s", directory, name);
			if (length >= 0 && (size_t)length < capacity) entry = program->Load(full, &error);
		}
	}
	CloseLibrary((Library_t *)program);
	return entry;
}

static void ShellRun(ShellConfig *config, const char *args)
{
	ShellJob *job = NULL;
	for (unsigned i = 0; i < SHELL_JOB_COUNT; i++)
	{
		ShellJob *candidate = &shell_jobs[i];
		uint32_t state = __atomic_load_n(&candidate->state, __ATOMIC_ACQUIRE);
		if (state != SHELL_JOB_ACTIVE &&
			__atomic_compare_exchange_n(&candidate->state, &state, SHELL_JOB_ACTIVE, false,
				__ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
		{
			job = candidate;
			if (state == SHELL_JOB_DONE) JoinTask(&job->task);
			break;
		}
	}
	if (!job) { ShellWrite("All background job slots are in use.\n"); return; }

	lv_strlcpy(job->args, args, sizeof(job->args));
	char *cursor = job->args;
	char *name = ShellToken(&cursor);

	if (!name || !*name) goto usage;

	job->argc = 1;
	job->argv[0] = job->program;
	while (!ShellEnd(cursor))
	{
		if (job->argc >= DOS_MAX_ARGUMENTS) goto usage;
		char *argument = ShellToken(&cursor);
		if (!argument) goto usage;
		job->argv[job->argc++] = argument;
	}

	job->argv[job->argc] = NULL;
	job->entry = (int (*)(int, char **))ShellLoadProgram(config, name, job->program, sizeof(job->program));

	if (!job->entry)
	{
		ShellWrite("Cannot load program.\n");
		goto failed;
	}

	job->task = (Task_t){ .tc_Name = "spiceshell.run" };

	if (!PrepareTaskJoin(&job->task))
	{
		ShellWrite("Could not reserve a job.\n");
		goto failed;
	}
	if (!AddTask(&job->task, ShellRunEntry, job->stack, sizeof(job->stack), 1))
	{
		CancelTaskJoin(&job->task);
		ShellWrite("Could not start program.\n");
		goto failed;
	}

	ShellNumber("Started job ", SHELL_WINDOW_COUNT + 1 + (uint64_t)(job - shell_jobs));

	return;

usage:
	ShellWrite("Usage: RUN <program> [arguments]\n");
failed:
	__atomic_store_n(&job->state, 0, __ATOMIC_RELEASE);
}

static void ShellWasmRun(ShellConfig *config, char *args)
{
	ShellSession *session = ShellCurrent();
	char *name = ShellToken(&args);
	if (!name || !*name || !ShellAbsolute(config,name,session->wasm_path,sizeof(session->wasm_path)))
		goto usage;
	session->wasm_argc = 1;
	session->wasm_argv[0] = session->wasm_path;
	while (!ShellEnd(args))
	{
		if (session->wasm_argc >= DOS_MAX_ARGUMENTS) goto usage;
		char *arg = ShellToken(&args);
		if (!arg) goto usage;
		session->wasm_argv[session->wasm_argc++] = arg;
	}
	session->ui_action = SHELL_UI_WASM;
	return;
usage:
	ShellWrite("Usage: WASMRUN <file.wasm> [arguments]\n");
}

static void ShellStatus(void)
{
	for (unsigned i = 0; i < SHELL_WINDOW_COUNT; i++)
		if (__atomic_load_n(&shell_sessions[i].active, __ATOMIC_ACQUIRE))
			ShellNumber("SpiceShell ", i + 1);
	for (unsigned i = 0; i < SHELL_JOB_COUNT; i++)
		if (__atomic_load_n(&shell_jobs[i].state, __ATOMIC_ACQUIRE) == SHELL_JOB_ACTIVE)
			ShellNumber("Background job ", SHELL_WINDOW_COUNT + 1 + i);
}

static void ShellBreak(char *args)
{
	uint64_t id;
	if (!ShellUint(ShellToken(&args), &id) || !id ||
		(!ShellEnd(args) && (!ShellIs(ShellArgument(args), "c"))))
	{
		ShellWrite("Usage: BREAK <process-number> [C]\n");
		return;
	}
	if (id > SHELL_WINDOW_COUNT)
	{
		ShellWrite("Native jobs do not expose a break signal.\n");
		return;
	}
	ShellSession *target = &shell_sessions[id - 1];
	if (__atomic_load_n(&target->state, __ATOMIC_ACQUIRE) != SHELL_PENDING)
	{
		ShellWrite("That shell has no command in progress.\n");
		return;
	}
	__atomic_store_n(&target->interrupted, 1, __ATOMIC_RELEASE);
}

static void ShellDispatch(ShellConfig *config, char *line, unsigned depth)
{
	ShellSession *session = ShellCurrent();

	if (__atomic_load_n(&session->interrupted, __ATOMIC_ACQUIRE) || session->ui_action != SHELL_UI_NONE) return;
	if (depth >= 5) { ShellWrite("Command nesting limit reached.\n"); return; }

	while (*line == ' ' || *line == '\t') line++;

	if (!*line || *line == ';' || *line == '#') return;

	char *args = line;
	while (*args && *args != ' ' && *args != '\t') args++;
	char *separator = args;
	char saved = *args;

	if (*args) *args++ = 0;

	const char *command = line;
	for (unsigned i = 0; i < SHELL_TABLE_LIMIT; i++)
	{
		ShellBinding *alias = &config->aliases[i];

		if (!alias->name[0] || !ShellIs(command, alias->name) || ShellIs(command, "alias")) continue;

		char expanded[DOS_MAX_COMMAND_LENGTH + 1];
		int count = lv_snprintf(expanded, sizeof(expanded), "%s %s", alias->value, args);

		if (count < 0 || (size_t)count >= sizeof(expanded)) ShellWrite("Alias expansion is too long.\n");
		else ShellDispatch(config, expanded, depth + 1);

		return;
	}

	if (ShellIs(command, "help"))
	{
		ShellWrite("Files: DIR LIST COPY DELETE/DEL/RM MOVE RENAME TYPE/CAT INFO ASSIGN\n"
			"Access: GRANT REVOKE PROTECT SNOOPCAP <path>\n"
			"Shell: RUN WASMRUN STATUS BREAK AVAIL VERSION DATE NEWSHELL ENDCLI EXECUTE PATH ALIAS ECHO\n"
			"Packages: SPICEPKG INSTALL <package> or SPICEPKG UNINSTALL <id>\n"
			"Also: CD PWD MKDIR/MD RMDIR/RD CLEAR EXIT\n"
			"Quote paths with spaces in commands taking multiple arguments.\n");
	}
	else if (ShellIs(command, "spicepkg")) ShellPackage(config, args);
	else if (ShellIs(command, "echo")) { ShellWrite(ShellArgument(args)); ShellWrite("\n"); }
	else if (ShellIs(command, "status")) ShellStatus();
	else if (ShellIs(command, "break")) ShellBreak(args);
	else if (ShellIs(command, "avail"))
	{
		ShellNumber("Free Fast RAM (bytes): ", AvailMem(MEMF_FAST));
		ShellNumber("Free Chip RAM (bytes): ", AvailMem(MEMF_CHIP));
	}
	else if (ShellIs(command, "version"))
	{
		Library_t *exec = OpenLibrary("exec.library", 1);
		if (exec)
		{
			char version[80];
			lv_snprintf(version, sizeof(version), "SPICEOS Exec %u.%u\nWorkbench module format %u\n",
				exec->version, exec->revision, WORKBENCH_MODULE_VERSION);
			ShellWrite(version);
			CloseLibrary(exec);
		}
	}
	else if (ShellIs(command, "date"))
	{
		if (ShellEnd(args)) ShellDate();
		else ShellWrite("The platform clock is read-only.\n");
	}
	else if (ShellIs(command, "newshell")) session->ui_action = SHELL_UI_NEW;
	else if (ShellIs(command, "endcli") || ShellIs(command, "exit")) session->ui_action = SHELL_UI_CLOSE;
	else if (ShellIs(command, "clear") || ShellIs(command, "cls")) session->ui_action = SHELL_UI_CLEAR;
	else if (!dos) ShellWrite("DOS filesystem unavailable.\n");
	else if (ShellIs(command, "assign")) ShellBindingCommand(config, true, args);
	else if (ShellIs(command, "alias")) ShellBindingCommand(config, false, args);
	else if (ShellIs(command, "path")) ShellSearchPath(config, args);
	else if (ShellIs(command, "run")) ShellRun(config, args);
	else if (ShellIs(command, "wasmrun")) ShellWasmRun(config, args);
	else if (ShellIs(command, "info"))
	{
		if (!ShellHasFileInfo()) return;
		SpiceFSSpace_t space;
		int result = dos->GetSpace(&space);
		if (result) ShellError(result);
		else
		{
			ShellWrite("SYS: SpiceFS\n");
			ShellNumber("Capacity (bytes): ", space.capacity);
			ShellNumber("Free (bytes): ", space.free_bytes);
		}
	}
	else if (ShellIs(command, "grant") || ShellIs(command, "revoke") || ShellIs(command, "protect"))
		ShellAccess(config, command, args);
	else if (ShellIs(command, "copy") || ShellIs(command, "move") || ShellIs(command, "rename"))
	{
		char *source = ShellToken(&args), *target = ShellToken(&args);
		SpiceFSMove_t move;
		if (!source || !target || !*source || !*target || !ShellEnd(args) ||
			!ShellPath(config, source, move.source, sizeof(move.source)) ||
			!ShellPath(config, target, move.destination, sizeof(move.destination)))
			ShellWrite("Usage: COPY | MOVE | RENAME <source> <destination>\n");
		else if (ShellIs(command, "copy"))
		{
			if (dos->library.version >= DOS_FLAGS_LIBRARY_VERSION) ShellError(ShellCopy(move.source, move.destination));
			else ShellWrite("This command requires dos.library version 2.\n");
		}
		else if (dos->library.version >= DOS_MOVE_LIBRARY_VERSION) ShellError(dos->MovePaths(&move, 1));
		else ShellWrite("This command requires dos.library version 4.\n");
	}
	else
	{
		char path[SPICE_FS_MAX_PATH + 1];
		char *value = ShellArgument(args);
		bool bare = !ShellIs(command, "pwd") && !ShellIs(command, "cd") &&
			!ShellIs(command, "dir") && !ShellIs(command, "type") && !ShellIs(command, "cat") &&
			!ShellIs(command, "md") && !ShellIs(command, "mkdir") && !ShellIs(command, "rd") && !ShellIs(command, "rmdir") &&
			!ShellIs(command, "delete") && !ShellIs(command, "del") && !ShellIs(command, "rm") &&
			!ShellIs(command, "list") && !ShellIs(command, "snoopcap") && !ShellIs(command, "execute");
		if (bare)
		{
			*separator = saved;
			if (!ShellPath(config, ShellArgument(line), path, sizeof(path)) || dos->ChangeDir(path))
				ShellWrite("Unknown command or directory. Type HELP for commands.\n");
			return;
		}
		if (!ShellPath(config, value, path, sizeof(path))) { ShellWrite("Unknown assign or path too long.\n"); return; }
		if (ShellIs(command, "pwd") || (ShellIs(command, "cd") && !*path))
		{
			char cwd[SPICE_FS_MAX_PATH + 1];
			if (dos->GetCurrentDir(cwd, sizeof(cwd)) >= 0) { ShellWrite("/"); ShellWrite(cwd); ShellWrite("\n"); }
		}
		else if (ShellIs(command, "dir")) ShellList(path);
		else if (ShellIs(command, "list") || ShellIs(command, "snoopcap"))
		{
			if (!*path && ShellIs(command, "list") && ShellHasFileInfo()) ShellDirectoryAccess();
			else if (*path && strcmp(path, "--watch")) ShellDetails(path);
			else ShellWrite("Usage: LIST <path> or SNOOPCAP <path>. Live watching requires Charlita.\n");
		}
		else if (ShellIs(command, "type") || ShellIs(command, "cat"))
		{
			if (*path) ShellType(path); else ShellWrite("Usage: TYPE <file>\n");
		}
		else if (ShellIs(command, "execute"))
		{
			if (*path) ShellScript(config, path, depth); else ShellWrite("Usage: EXECUTE <script>\n");
		}
		else if (!*path) ShellError(DOS_EINVAL);
		else if (ShellIs(command, "cd")) ShellError(dos->ChangeDir(path));
		else if (ShellIs(command, "md") || ShellIs(command, "mkdir")) ShellError(dos->CreateDir(path));
		else if (ShellIs(command, "rd") || ShellIs(command, "rmdir")) ShellError(dos->DeleteDir(path));
		else ShellError(dos->DeleteFile(path));
	}
}
