/* The worker owns its DOS current directory and never calls LVGL widgets. */
enum { 
	SHELL_IDLE, 
	SHELL_PENDING, 
	SHELL_DONE 
};

enum {
	SHELL_WINDOW_COUNT = 3
};

enum {
	SHELL_UI_NONE,
	SHELL_UI_NEW,
	SHELL_UI_CLOSE,
	SHELL_UI_CLEAR,
	SHELL_UI_WASM
};

typedef struct {
	DesktopWindow window;
	Task_t task;
	_Alignas(16) uint8_t stack[32768];
	volatile uint32_t state, active, interrupted, package_progress;
	uint32_t shown_package_progress;
	bool ready, reset;
	unsigned ui_action;
	char command[DOS_MAX_COMMAND_LENGTH + 1];
	char wasm_path[SASOS_FS_MAX_PATH + 1];
	const char *wasm_argv[DOS_MAX_ARGUMENTS];
	int wasm_argc;
	char cwd[SASOS_FS_MAX_PATH + 1];
	char output[4096], history[8192];
	size_t output_size;
	lv_obj_t *log, *input, *prompt;
} ShellSession;

static ShellSession shell_sessions[SHELL_WINDOW_COUNT];

static ShellSession *ShellCurrent(void)
{
	const Task_t *task = GetCurrentTask();
	for (unsigned i = 0; i < SHELL_WINDOW_COUNT; i++)
		if (task == &shell_sessions[i].task) return &shell_sessions[i];
	return NULL;
}

static void ShellOpenSession(ShellSession *session);

static void ShellWrite(const char *text)
{
	ShellSession *session = ShellCurrent();
	size_t available = sizeof(session->output) - session->output_size - 1;
	size_t length = LV_MIN(lv_strlen(text), available);
	memcpy(session->output + session->output_size, text, length);
	session->output_size += length;
	session->output[session->output_size] = 0;
}

static bool ShellIs(const char *command, const char *name)
{
	while (*command && *name)
	{
		char c = *command++;
		if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
		if (c != *name++) return false;
	}
	return !*command && !*name;
}

static void ShellList(const char *path_arg)
{
	ShellSession *session = ShellCurrent();
	DOSDirectory_t *directory = dos->OpenDir(*path_arg ? path_arg : ".");
	if (!directory)
	{
		ShellWrite("Cannot open directory.\n");
		return;
	}
	SasosFSFileInfo_t entry;
	int result;
	while ((result = dos->ReadDir(directory, &entry)) > 0)
	{
		if (session->output_size + lv_strlen(entry.name) + 32 >= sizeof(session->output))
		{
			ShellWrite("[listing truncated]\n");
			break;
		}
		ShellWrite(entry.name);
		ShellWrite(entry.is_directory ? "/\n" : "\n");
	}
	dos->CloseDir(directory);
	if (result < 0) ShellWrite("Directory read failed.\n");
	if (!session->output_size) ShellWrite("(empty directory)\n");
}

static void ShellType(const char *path_arg)
{
	ShellSession *session = ShellCurrent();
	DOSFile_t *file = dos->OpenFile(path_arg, DOS_MODE_READ);
	if (!file)
	{
		ShellWrite("Cannot open file.\n");
		return;
	}
	size_t limit = sizeof(session->output) - 40;
	int64_t count = 0;
	while (session->output_size < limit)
	{
		count = dos->ReadFile(file, session->output + session->output_size, limit - session->output_size);
		if (count <= 0) break;
		session->output_size += (size_t)count;
	}

	dos->CloseFile(file);
	WB_SanitizePreview(session->output, session->output_size);
	session->output[session->output_size] = 0;

	if (count < 0) ShellWrite("\nFile read failed.");
	if (session->output_size >= limit) ShellWrite("\n[preview limit reached]");
	if (!session->output_size || session->output[session->output_size - 1] != '\n') ShellWrite("\n");
}

static char *ShellArgument(char *text)
{
	while (*text == ' ' || *text == '\t') text++;
	size_t length = lv_strlen(text);
	while (length && (text[length - 1] == ' ' || text[length - 1] == '\t'))
		text[--length] = 0;
	if (length >= 2 && (*text == '"' || *text == '\'') && text[length - 1] == *text)
	{
		text[length - 1] = 0;
		text++;
	}
	return text;
}

#include "spice_commands.inc"

static void ShellWorker(void)
{
	ShellSession *session = ShellCurrent();
	ShellConfig config = {0};
	for (;;)
	{
		uint32_t state = __atomic_load_n(&session->state, __ATOMIC_ACQUIRE);
		if (state != SHELL_PENDING)
		{
			WaitWord(&session->state, state);
			continue;
		}
		session->output_size = 0;
		session->output[0] = 0;
		session->ui_action = SHELL_UI_NONE;
		if (session->reset)
		{
			config = (ShellConfig){0};
			if (dos) dos->ChangeDir("/");
			session->reset = false;
		}
		else ShellDispatch(&config, session->command, 0);
		WB_SanitizePreview(session->output, session->output_size);
		if (dos) dos->GetCurrentDir(session->cwd, sizeof(session->cwd));
		__atomic_store_n(&session->state, SHELL_DONE, __ATOMIC_RELEASE);
	}
}

static void ShellAppend(ShellSession *session, const char *text)
{
	size_t used = lv_strlen(session->history);
	size_t count = lv_strlen(text);
	while (used + count >= sizeof(session->history))
	{
		const char *line = strchr(session->history, '\n');
		size_t drop = line ? (size_t)(line + 1 - session->history) : used;
		memmove(session->history, session->history + drop, used - drop + 1);
		used -= drop;
	}
	lv_strlcpy(session->history + used, text, sizeof(session->history) - used);
}

static void ShellRender(ShellSession *session)
{
	lv_label_set_text(session->log, session->history);
	lv_obj_t *scroll = lv_obj_get_parent(session->log);
	lv_obj_update_layout(scroll);
	lv_obj_scroll_to_y(scroll, lv_obj_get_scroll_y(scroll) + lv_obj_get_scroll_bottom(scroll), LV_ANIM_OFF);
	lv_label_set_text_fmt(session->prompt, "/%s>", session->cwd);
}

static void ShellCollect(lv_timer_t *timer)
{
	ShellSession *session = lv_timer_get_user_data(timer);
	if (lv_obj_has_flag(session->window.frame, LV_OBJ_FLAG_HIDDEN) && !session->window.restore_button)
		__atomic_store_n(&session->active, 0, __ATOMIC_RELEASE);
	if (__atomic_load_n(&session->state, __ATOMIC_ACQUIRE) != SHELL_DONE)
	{
		uint32_t progress = __atomic_load_n(&session->package_progress, __ATOMIC_ACQUIRE);
		if (progress && progress != session->shown_package_progress)
		{
			char bar[21];
			unsigned filled = (progress - 1) / 5;
			for (unsigned i = 0; i < 20; i++) bar[i] = i < filled ? '#' : '-';
			bar[20] = 0;
			lv_label_set_text_fmt(session->prompt, "[%s] %u%%", bar, (unsigned)progress - 1);
			session->shown_package_progress = progress;
		}
		return;
	}
	__atomic_store_n(&session->package_progress, 0, __ATOMIC_RELEASE);
	session->shown_package_progress = 0;
	if (session->ui_action == SHELL_UI_CLEAR) session->history[0] = 0;
	ShellAppend(session, session->output);
	if (session->ui_action == SHELL_UI_WASM &&
		!wb_launch_wasm(dos,session->wasm_path,session->wasm_argc,session->wasm_argv))
		ShellAppend(session,"WebAssembly launch failed.\n");
	if (session->ui_action == SHELL_UI_CLOSE)
	{
		RemoveRestoreButton(&session->window);
		session->window.saved_focus = NULL;
		lv_obj_add_flag(session->window.frame, LV_OBJ_FLAG_HIDDEN);
		__atomic_store_n(&session->active, 0, __ATOMIC_RELEASE);
		if (lv_group_get_focused(lv_group_get_default()) == session->input)
			lv_group_focus_next(lv_group_get_default());
	}
	if (session->ui_action == SHELL_UI_NEW)
	{
		ShellSession *next = NULL;
		for (unsigned i = 0; i < SHELL_WINDOW_COUNT; i++)
		{
			ShellSession *candidate = &shell_sessions[i];
			if (candidate != session && !__atomic_load_n(&candidate->active, __ATOMIC_ACQUIRE) &&
				__atomic_load_n(&candidate->state, __ATOMIC_ACQUIRE) == SHELL_IDLE)
			{
				next = candidate;
				break;
			}
		}
		if (next)
		{
			next->history[0] = 0;
			ShellOpenSession(next);
			if (next->ready)
			{
				next->reset = true;
				__atomic_store_n(&next->state, SHELL_PENDING, __ATOMIC_RELEASE);
				WakeWord(&next->state, 1);
			}
		}
		else ShellAppend(session, "All SpiceShell windows are in use.\n");
	}
	ShellRender(session);
	__atomic_store_n(&session->state, SHELL_IDLE, __ATOMIC_RELEASE);
}

static void ShellSubmit(lv_event_t *event)
{
	ShellSession *session = lv_event_get_user_data(event);
	if (lv_obj_has_flag(session->window.frame, LV_OBJ_FLAG_HIDDEN) ||
		__atomic_load_n(&session->state, __ATOMIC_ACQUIRE) != SHELL_IDLE) return;

	char line[sizeof(session->command)];
	const char *input = lv_textarea_get_text(session->input);

	if (lv_strlen(input) >= sizeof(line))
	{
		ShellAppend(session, "Command exceeds the DOS byte limit.\n");
		ShellRender(session);
		return;
	}

	lv_strlcpy(line, input, sizeof(line));
	char *command = line;
	while (*command == ' ' || *command == '\t') command++;
	size_t length = lv_strlen(command);
	while (length && (command[length - 1] == ' ' || command[length - 1] == '\t'))
		command[--length] = 0;

	if (!length) return;

	lv_textarea_set_text(session->input, "");

	ShellAppend(session, "/");
	ShellAppend(session, session->cwd);
	ShellAppend(session, "> ");
	ShellAppend(session, command);
	ShellAppend(session, "\n");

	if (session->ready)
	{
		lv_strlcpy(session->command, command, sizeof(session->command));
		__atomic_store_n(&session->interrupted, 0, __ATOMIC_RELEASE);
		ShellRender(session);
		__atomic_store_n(&session->state, SHELL_PENDING, __ATOMIC_RELEASE);
		WakeWord(&session->state, 1);
	}
	else
	{
		ShellAppend(session, "Could not start the shell worker.\n");
		ShellRender(session);
	}
}

static void ShellOpenSession(ShellSession *session)
{
	__atomic_store_n(&session->active, 1, __ATOMIC_RELEASE);
	bool exists = session->window.frame != NULL;
	int width = LV_MIN(640, ScreenWidth() - 24);
	int height = LV_MIN(360, ScreenHeight() - 78);
	char title[32];
	unsigned index = (unsigned)(session - shell_sessions);
	lv_snprintf(title, sizeof(title), "SpiceShell %u", index + 1);
	Window(&session->window, title, (ScreenWidth() - width) / 2, 32 + (int)index * 12, width, height);

	if (!exists)
	{
		lv_obj_add_event_cb(session->window.frame, Geometry, LV_EVENT_SIZE_CHANGED, &session->window);
		lv_obj_set_flex_flow(session->window.content, LV_FLEX_FLOW_COLUMN);
		lv_obj_set_style_bg_color(session->window.content, lv_color_hex(0x111827), 0);
		lv_obj_set_style_pad_all(session->window.content, 6, 0);
		lv_obj_set_style_pad_row(session->window.content, 4, 0);

		lv_obj_t *scroll = Box(session->window.content, lv_pct(100), 0, 0x111827);
		lv_obj_set_flex_grow(scroll, 1);
		lv_obj_add_flag(scroll, LV_OBJ_FLAG_SCROLLABLE);
		lv_obj_set_scroll_dir(scroll, LV_DIR_VER);
		session->log = Label(scroll, "");
		lv_obj_set_width(session->log, lv_pct(100));
		lv_obj_set_style_text_color(session->log, lv_color_hex(0xdbeafe), 0);

		lv_obj_t *row = Box(session->window.content, lv_pct(100), 28, 0x111827);
		lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
		lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
		lv_obj_set_style_pad_column(row, 6, 0);
		session->prompt = Label(row, "/>");
		lv_obj_set_style_max_width(session->prompt, lv_pct(36), 0);
		lv_label_set_long_mode(session->prompt, LV_LABEL_LONG_DOT);
		lv_obj_set_style_text_color(session->prompt, lv_color_hex(0x99f6e4), 0);
		session->input = lv_textarea_create(row);
		lv_textarea_set_one_line(session->input, true);
		lv_textarea_set_max_length(session->input, DOS_MAX_COMMAND_LENGTH);
		lv_obj_set_height(session->input, lv_pct(100));
		lv_obj_set_flex_grow(session->input, 1);
		lv_obj_set_style_pad_all(session->input, 4, 0);
		lv_obj_set_style_bg_color(session->input, lv_color_hex(0x22314b), 0);
		lv_obj_set_style_bg_opa(session->input, LV_OPA_COVER, 0);
		lv_obj_set_style_text_color(session->input, lv_color_hex(0xf0f6ff), 0);
		lv_obj_set_style_border_width(session->input, 1, 0);
		lv_obj_set_style_border_color(session->input, lv_color_hex(0x526d8b), 0);
		lv_obj_set_style_radius(session->input, 4, 0);
		lv_obj_set_style_outline_width(session->input, 1, LV_STATE_FOCUSED);
		lv_obj_set_style_outline_color(session->input, lv_color_hex(0x76b5f5), LV_STATE_FOCUSED);
		lv_obj_set_style_border_side(session->input, LV_BORDER_SIDE_LEFT, LV_PART_CURSOR);
		lv_obj_set_style_border_width(session->input, 1, LV_PART_CURSOR);
		lv_obj_set_style_border_color(session->input, lv_color_hex(0xf0f6ff), LV_PART_CURSOR);
		lv_obj_add_event_cb(session->input, ShellSubmit, LV_EVENT_READY, session);
		ShellAppend(session, "SpiceShell. Type HELP for commands.\n");
		ShellRender(session);
		lv_strlcpy(session->task.tc_Name, "workbench.spiceshell", sizeof(session->task.tc_Name));
		session->ready = AddTask(&session->task, ShellWorker, session->stack, sizeof(session->stack), 2);
		lv_timer_create(ShellCollect, 25, session);
	}
	lv_group_focus_obj(session->input);
}

static void OpenShell(lv_event_t *event)
{
	(void)event;
	HideMenu();
	ShellOpenSession(&shell_sessions[0]);
}
