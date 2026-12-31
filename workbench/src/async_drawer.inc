/* Filesystem work owns no LVGL objects. Generation-tagged results transfer
 * ownership over bounded SPSC queues; only the UI mutates widgets/models. */

enum {
	FILE_DIR,
	FILE_PREVIEW,
	FILE_DEFAULTS,
	FILE_APP0,
	FILE_APP1,
	FILE_APP2,
	FILE_APP3,
	FILE_OPERATION,
	FILE_JOB_COUNT
};

enum {
	FILE_ENTRY,
	FILE_ICON,
	FILE_FINISHED,
	FILE_TEXT,
	FILE_DEFAULT_ICON,
	FILE_APPLICATION,
	FILE_OPERATION_DONE
};

#define FILE_QUEUE_SIZE 32u
#define ICON_CELL_W 100
#define ICON_CELL_H 82

typedef struct FileJob {
	unsigned kind,generation;
	char path[64],destination[64];
	void *payload;
	size_t bytes;
	unsigned operation;
	struct FileJob *next;
} FileJob;

typedef struct FileResult {
	unsigned kind,job,generation,priority;
	int status;
	int32_t x,y;unsigned positioned;
	void *entry;
	SpiceFSFileInfo_t info;
	uint8_t data[] __attribute__((aligned(16)));
} FileResult;

typedef struct DirectoryItem {
	SpiceFSFileInfo_t info;
	lv_image_dsc_t image;
	FileResult *icon;
	unsigned icon_priority;
	int32_t x,y;unsigned positioned,selected;
} DirectoryItem;

typedef struct IconCell {
	lv_obj_t *button,*image,*label;
	DirectoryItem *item;
	const void *source;
	int selected;
} IconCell;

static FileJob *file_requests[FILE_QUEUE_SIZE],*file_pending[FILE_JOB_COUNT];
static FileResult *file_results[FILE_QUEUE_SIZE];
static _Alignas(64) uint32_t file_request_head,file_request_tail;
static _Alignas(64) uint32_t file_result_head,file_result_tail;
static uint32_t file_generation[FILE_JOB_COUNT];
static int file_pending_presented[FILE_JOB_COUNT],file_worker_ready;
static Task_t file_task={.tc_Name="workbench.files"};
static _Alignas(16) uint8_t file_stack[32768];
static DirectoryItem **directory_items;
static size_t directory_count,directory_capacity;
static IconCell *icon_cells;
static size_t icon_cell_count;
static lv_obj_t *icon_space;
static DirectoryItem *selected_item,*last_clicked_item;
static uint32_t last_click_tick;
static int directory_loading,directory_error;
static FileResult *default_icon_results[12];
static lv_image_dsc_t default_icon_descriptors[12];
/* Requests, first shell frames, entries received, visible cells, finished jobs. */
volatile uint32_t wb_drawer_diagnostics[9];
volatile uint64_t wb_drawer_timing[4],wb_preview_timing[3];
volatile int32_t wb_window_geometry[5];

static uint64_t FileTime(void){
	uint64_t t;
	__asm__ volatile("rdtime %0":"=r"(t));
	return t;
}

static void FilePumpOperation(void);
static void DragCancel(void);
static void DragTick(void);
static void MoveToDialog(lv_event_t *);
static FileJob *operation_head,*operation_tail;
static uint64_t file_status_until;

static int FileCurrent(const FileJob *job)
{
	return job->kind == FILE_OPERATION||job->generation == __atomic_load_n(&file_generation[job->kind],__ATOMIC_ACQUIRE);
}

static FileResult *FileAllocate(const FileJob *job,unsigned kind,size_t bytes)
{
	FileResult *r = AllocVec(sizeof(*r)+bytes,MEMF_CLEAR);

	if(!r)return NULL;

	r->kind       = kind;
	r->job        = job->kind;
	r->generation = job->generation;

	return r;
}

static void FileSend(const FileJob *job,FileResult *result)
{
	if(!result)return;

	uint32_t sleep_word = 0;
	while(FileCurrent(job))
	{
		uint32_t h = __atomic_load_n(&file_result_head,__ATOMIC_RELAXED),t = __atomic_load_n(&file_result_tail,__ATOMIC_ACQUIRE);

		if(h - t < FILE_QUEUE_SIZE)
		{
			file_results[h%FILE_QUEUE_SIZE] = result;
			__atomic_store_n(&file_result_head,h + 1,__ATOMIC_RELEASE);

			return;
		}
		if(job->kind != FILE_OPERATION) FilePumpOperation();

		uint64_t now;__asm__ volatile("rdtime %0":"=r"(now));
		WaitWordUntil(&sleep_word,0,now + 40000);
	}
	FreeVec(result);
}

static FileResult *FileTake(void)
{
	uint32_t t = __atomic_load_n(&file_result_tail,__ATOMIC_RELAXED),h = __atomic_load_n(&file_result_head,__ATOMIC_ACQUIRE);

	if(t == h)return NULL;

	FileResult *r = file_results[t%FILE_QUEUE_SIZE];
	__atomic_store_n(&file_result_tail,t + 1,__ATOMIC_RELEASE);

	return r;
}

static int FileSidecar(const char *name)
{
	return Suffix(name,"info") ? 2 : Suffix(name,"icon") ? 1 : 0;
}

static FileResult *FileReadIcon(const FileJob *job,const char *name)
{
	char target[64];
	size_t base = strlen(job->path),n = strlen(name);

	if(base + n + 2 > sizeof(target)) return NULL;

	memcpy(target,job->path,base);

	if(base && target[base-1]!='/') target[base++]='/';

	memcpy(target + base,name,n + 1);
	DOSFile_t *f = dos->OpenFile(target,DOS_MODE_READ);

	if(!f)return NULL;

	uint8_t bytes[610];
	int64_t length = dos->ReadFile(f,bytes,sizeof(bytes));
	dos->CloseFile(f);
	FileResult *r = FileAllocate(job,FILE_ICON,4096);

	if(!r)return NULL;
	if(length <= 0||!WB_DecodeNativeIcon(bytes,length,(uint32_t *)r->data))
	{
		FreeVec(r);
		return NULL;
	}
	return r;
}

#include "file_operations.inc"

typedef struct Sidecar {
	struct Sidecar *next;
	char name[64];
} Sidecar;

static void FileEnumerate(const FileJob *job)
{
	Sidecar *sidecars = NULL;
	int status = DOS_EIO;
	size_t layout_size;
	void *layout = FileLayoutRead(job->path,&layout_size);

	if(!strcmp(job->path,"/Trash")) dos->CreateDir("/Trash");

	DOSDirectory_t *dir = dos->OpenDir(job->path);

	if(dir)
	{
		SpiceFSFileInfo_t info;
		while(FileCurrent(job) && (status = dos->ReadDir(dir,&info)) == 1)
		{
			FilePumpOperation();
			if(!strcmp(info.name,WB_LAYOUT_NAME))continue;
			if(!info.is_directory && FileSidecar(info.name))
			{
				Sidecar *side = AllocVec(sizeof(*side),MEMF_CLEAR);
				if(side)
				{
					memcpy(side->name,info.name,sizeof(side->name));
					side->next = sidecars;
					sidecars = side;
				}
				continue;
			}
			FileResult *r = FileAllocate(job,FILE_ENTRY,0);

			if(!r)
			{
				status = DOS_ENOSPC;
				break;
			}
			r->info = info;
			FileLayoutFor(r,layout);
			FileSend(job,r);
		}
		dos->CloseDir(dir);
	}
	if(layout)FreeVec(layout);

	while(sidecars)
	{
		Sidecar *side = sidecars;
		sidecars = side->next;

		if(FileCurrent(job))
		{
			FileResult *r = FileReadIcon(job,side->name);
			if(r)
			{
				r->priority = FileSidecar(side->name);
				memcpy(r->info.name,side->name,64);
				char *dot = strrchr(r->info.name,'.');

				if(dot)*dot = 0;

				FileSend(job,r);
			}
		}
		FreeVec(side);
	}
	FileResult *done = FileAllocate(job,FILE_FINISHED,0);

	if(done)done->status = status < 0 ? status : 0;

	FileSend(job,done);
}

static void FilePreview(const FileJob *job)
{
	FileResult *r = FileAllocate(job,FILE_TEXT,2049);

	if(!r)return;

	const char *error = "Cannot open file.";
	DOSFile_t *f = dos->OpenFile(job->path,DOS_MODE_READ);

	if(f)
	{
		int64_t n = dos->ReadFile(f,r->data,2048);
		dos->CloseFile(f);

		if(n >= 0)
		{
			WB_SanitizePreview((char *)r->data,n);
			r->data[n] = 0;
			error = NULL;
		}
		else error = "Cannot read file.";
	}
	if(error)strcpy((char *)r->data,error);

	FileSend(job,r);
}

static void FileDefaults(const FileJob *job)
{
	static const char *names[] = {
		"unknown",
		"drawer",
		"text",
		"mod",
		
		"audio",
		"video",
		"picture",
		"archive",
		"document",
		"web",
		"program",
		"trash"
	};

	for(unsigned i = 0;i < 12 && FileCurrent(job);i++)
	{
		char name[64];
		FileResult *r = NULL;
		for(unsigned suffix = 0;suffix < 2 && !r;suffix++)
		{
			/* No formatting routines from LVGL may be called in this task. */
			size_t len = strlen(names[i]);
			memcpy(name,"def_",4);
			memcpy(name + 4,names[i],len);
			memcpy(name + 4 + len,suffix ? ".icon" : ".info",6);
			r = FileReadIcon(job,name);
		}

		if(r)
		{
			r->kind     = FILE_DEFAULT_ICON;
			r->priority = i;
			FileSend(job,r);
		}
	}
}

static void FileApplication(const FileJob *job)
{
	FileResult *r = FileAllocate(job,FILE_APPLICATION,0);

	if(!r)return;

	ProgramLibrary_t *library = (ProgramLibrary_t *)OpenLibrary(PROGRAM_LIBRARY_NAME,PROGRAM_LIBRARY_VERSION);
	r->status = DOS_EIO;
	r->entry  = library ? library->Load(job->path,&r->status) : NULL;

	if(library)CloseLibrary(&library->library);

	FileSend(job,r);
}

static void FileWorker(void)
{
	uint32_t sleep_word = 0;
	for(;;)
	{
		uint32_t t = __atomic_load_n(&file_request_tail,__ATOMIC_RELAXED),h = __atomic_load_n(&file_request_head,__ATOMIC_ACQUIRE);
		if(t != h)
		{
			FileJob *job = file_requests[t%FILE_QUEUE_SIZE];
			__atomic_store_n(&file_request_tail,t+1,__ATOMIC_RELEASE);

			if(FileCurrent(job))
			{
				if(job->kind == FILE_DIR) FileEnumerate(job);
				else if(job->kind == FILE_PREVIEW) FilePreview(job);
				else if(job->kind == FILE_DEFAULTS) FileDefaults(job);
				else if(job->kind == FILE_OPERATION) FileOperation(job);
				else FileApplication(job);
			}
			FileDisposeJob(job);
		}
		else
		{
			uint64_t now;
			__asm__ volatile("rdtime %0":"=r"(now));
			WaitWordUntil(&sleep_word,0,now + 50000);
		}
	}
}

static void FileWorkerStart(void)
{
	if(file_worker_ready)return;

	file_worker_ready = AddTask(&file_task,FileWorker,file_stack,sizeof(file_stack),2);
}

static int FileRequest(unsigned kind,const char *target)
{
	unsigned generation = __atomic_add_fetch(&file_generation[kind],1,__ATOMIC_RELEASE);

	if(file_pending[kind]) FreeVec(file_pending[kind]);

	file_pending[kind] = NULL;
	file_pending_presented[kind] = 0;
	FileJob *job = AllocVec(sizeof(*job),MEMF_CLEAR);

	if(!job)return 0;

	job->kind       = kind;
	job->generation = generation;
	strcpy(job->path,target);
	file_pending[kind] = job;
	wb_drawer_diagnostics[0]++;

	if(kind == FILE_DIR && file_list) lv_obj_invalidate(file_list);
	if(kind == FILE_PREVIEW && note_text) lv_obj_invalidate(note_text);

	WB_LVGLRequestFrame();

	return 1;
}

void WB_DesktopPresented(void)
{
	for(unsigned i = 0;i < FILE_JOB_COUNT;i++)
		if(file_pending[i] && !file_pending_presented[i])
		{
			file_pending_presented[i] = 1;
			wb_drawer_diagnostics[1]++;

			if(i == FILE_DIR)
			{
				wb_drawer_timing[1] = FileTime();
				wb_drawer_diagnostics[6] = directory_count;
			}
			if(i == FILE_PREVIEW) wb_preview_timing[1] = FileTime();
	}
}

#include "icon_drag.inc"

typedef struct RetiredDirectory {
	struct RetiredDirectory *next;
	DirectoryItem **items;
	size_t count,position;
} RetiredDirectory;

static RetiredDirectory *retired_directories;
static void FreeDirectoryItem(DirectoryItem *item)
{
	if(item->icon)
	{
		lv_image_cache_drop(&item->image);
		FreeVec(item->icon);
	}
	lv_free(item);
}

static void GridClear(void)
{
	DragCancel();
	for(size_t i = 0;i < icon_cell_count;i++)
	{
		lv_obj_remove_event_cb(icon_cells[i].button,IconSelect);
		lv_obj_add_flag(icon_cells[i].button,LV_OBJ_FLAG_HIDDEN);
		lv_image_set_src(icon_cells[i].image,default_file_icons[0]);
		icon_cells[i].source = NULL;
		icon_cells[i].item = NULL;
	}
	if(directory_count)
	{
		RetiredDirectory *old = lv_malloc(sizeof(*old));

		if(old)
		{
			*old = (RetiredDirectory) { retired_directories,directory_items,directory_count,0};
			retired_directories = old;
		}
		else
		{
			for(size_t i = 0;i < directory_count;i++) FreeDirectoryItem(directory_items[i]);
			lv_free(directory_items);
		}
		directory_items = NULL;
		directory_capacity = 0;
	}
	directory_count = 0;
	selected_item = last_clicked_item = NULL;
}

static void GridCollectRetired(void)
{
	for(unsigned budget = 0;budget < 8 && retired_directories;budget++)
	{
		RetiredDirectory *old = retired_directories;

		if(old->position < old->count) FreeDirectoryItem(old->items[old->position++]);
		if(old->position == old->count)
		{
			retired_directories = old->next;
			lv_free(old->items);
			lv_free(old);
		}
	}
}

static void GridDraw(void)
{
	if(!file_list||lv_obj_has_flag(browser.frame,LV_OBJ_FLAG_HIDDEN))return;

	int width = lv_obj_get_content_width(file_list),height = lv_obj_get_content_height(file_list);

	if(width < 1||height < 1)return;

	PlaceModels(width);
	int64_t right = width,bottom = height;
	for(size_t i = 0;i < directory_count;i++)
	{
		int64_t x = (int64_t)directory_items[i]->x + ICON_CELL_W,y = (int64_t)directory_items[i]->y + ICON_CELL_H;
		if(x > right) right=x;
		if(y > bottom) bottom = y;
	}
	if(right >= INT32_MAX) right = INT32_MAX - 1;
	if(bottom >= INT32_MAX) bottom = INT32_MAX - 1;
	if(!icon_space)
	{
		icon_space = Box(file_list,width,height,0x202a41);
		lv_obj_set_pos(icon_space,0,0);
		lv_obj_add_flag(icon_space,LV_OBJ_FLAG_PRESS_LOCK);
		lv_obj_add_event_cb(icon_space,GridBackground,LV_EVENT_ALL,NULL);
	}
	if(lv_obj_get_width(icon_space) != right||lv_obj_get_height(icon_space)!=bottom)
		lv_obj_set_size(icon_space,right,bottom);

	int sx = lv_obj_get_scroll_x(file_list),sy = lv_obj_get_scroll_y(file_list);
	size_t active = 0;
	unsigned created = 0;
	for(size_t index = 0;index < directory_count;index++)
	{
		DirectoryItem *item = directory_items[index];

		if(item->x + ICON_CELL_W < sx||item->x > sx + width||item->y + ICON_CELL_H < sy - ICON_CELL_H||item->y > sy + height + ICON_CELL_H)
			continue;
		if(active == icon_cell_count)
		{
			if(created++ == 4)break;

			IconCell *grown = lv_realloc(icon_cells,(icon_cell_count + 1) * sizeof(*icon_cells));

			if(!grown)break;

			icon_cells = grown;
			IconCell *cell = &icon_cells[icon_cell_count++];
			memset(cell,0,sizeof(*cell));
			cell->button = lv_button_create(icon_space);
			lv_obj_remove_style_all(cell->button);
			lv_obj_set_size(cell->button,ICON_CELL_W - 4,ICON_CELL_H - 4);
			lv_obj_add_flag(cell->button,LV_OBJ_FLAG_PRESS_LOCK|LV_OBJ_FLAG_ADV_HITTEST);
			lv_obj_set_style_radius(cell->button,6,0);
			lv_obj_set_style_bg_opa(cell->button, LV_OPA_COVER, 0);
			lv_obj_set_style_bg_color(cell->button,lv_color_hex(0x2c3956),0);
			lv_obj_set_style_outline_color(cell->button,lv_color_hex(0x356ba7),LV_STATE_FOCUS_KEY);
			lv_obj_set_style_outline_width(cell->button,1,LV_STATE_FOCUS_KEY);
			cell->image = lv_image_create(cell->button);
			lv_obj_align(cell->image,LV_ALIGN_TOP_MID,0,4);
			cell->label = Label(cell->button,"");
			lv_obj_set_width(cell->label,ICON_CELL_W-8);
			lv_obj_set_height(cell->label,28);
			lv_label_set_long_mode(cell->label,LV_LABEL_LONG_DOT);
			lv_obj_set_style_text_align(cell->label,LV_TEXT_ALIGN_CENTER,0);
			lv_obj_set_style_text_color(cell->label, lv_color_hex(0xe6eefb), 0);
			lv_obj_align(cell->label,LV_ALIGN_TOP_MID,0,44);
		}
		IconCell *cell = &icon_cells[active++];
		/* LVGL invalidates on every HIDDEN write, even if visibility is unchanged. */
		if(lv_obj_has_flag(cell->button,LV_OBJ_FLAG_HIDDEN))
			lv_obj_remove_flag(cell->button,LV_OBJ_FLAG_HIDDEN);

		if(lv_obj_get_x(cell->button) != item->x||lv_obj_get_y(cell->button) != item->y)
			lv_obj_set_pos(cell->button,item->x,item->y);
		if(cell->item != item)
		{
			cell->item = item;
			lv_label_set_text(cell->label,item->info.name);
			lv_obj_remove_event_cb(cell->button,IconSelect);
			lv_obj_add_event_cb(cell->button,IconSelect,LV_EVENT_ALL,item);
		}

		const void *source = item->icon ? (const void *) &item->image : FileIcon(&item->info);

		if(cell->source != source)
		{
			cell->source = source;
			lv_image_set_src(cell->image,source);
		}

		int selected = item->selected||item == drop_item;

		if(cell->selected != selected)
		{
			cell->selected = selected;
			lv_obj_set_style_bg_color(cell->button, lv_color_hex(selected ? 0x456897 : 0x2c3956), 0);
		}
	}
	for(size_t i = active;i < icon_cell_count;i++)
		if(!lv_obj_has_flag(icon_cells[i].button,LV_OBJ_FLAG_HIDDEN))
			lv_obj_add_flag(icon_cells[i].button,LV_OBJ_FLAG_HIDDEN);
	wb_drawer_diagnostics[3] = active;
}


static void ReadDirectory(void)
{
	file_status_until = 0;
	wb_drawer_timing[0] = FileTime();
	wb_drawer_timing[1] = wb_drawer_timing[2] = wb_drawer_timing[3] = 0;
	wb_drawer_diagnostics[5] = 0;
	GridClear();
	lv_obj_scroll_to(file_list,0,0,LV_ANIM_OFF);
	lv_label_set_text_fmt(path_label, "SYS:%s", path[1] ? path + 1 : "");
	lv_label_set_text(status_label,"Loading drawer...");
	const char *title = strrchr(path,'/');
	title = title && title[1] ? title + 1 : "System";
	lv_label_set_text_fmt(browser.title_label, "Desiree  |  %s", title);
	lv_label_set_text_fmt(browser.title_shadow, "Desiree  |  %s", title);
	directory_loading = 1;
	directory_error = 0;

	if(!FileRequest(FILE_DIR,path))
	{
		directory_loading = 0;
		lv_label_set_text(status_label,"Not enough memory to load this drawer.");
	}
	if(!file_worker_ready)
	{
		directory_loading = 0;
		lv_label_set_text(status_label,"File worker is unavailable.");
	}
	uart_puts("Workbench: drawer shell ");
	uart_puts(path);
	uart_puts("\r\n");
}

static void PreviewFile(const char *target)
{
	wb_preview_timing[0] = FileTime();
	wb_preview_timing[1] = wb_preview_timing[2] = 0;
	lv_textarea_set_text(note_text,"Loading file...");

	if(!FileRequest(FILE_PREVIEW,target))
		lv_textarea_set_text(note_text,"Not enough memory to load this file.");
}

typedef struct ApplicationLoad {
	DesktopWindow *window;
	const Application **application;
	const char *program;
	const char *title;
	char file[64];
	int loading;
} ApplicationLoad;

static ApplicationLoad application_loads[]={
	{
		.application = &modplayer,
		.program     = "MODPlayer",
		.title       = "MOD Player"
	},
	{
		.application = &mp3player,
		.program     = "MP3Player",
		.title       = "MP3 Player"
	},
	{
		.application = &videoplayer,
		.program     = "VideoPlayer",
		.title       = "Video Player"
	},
	{
		.application = &luregame,
		.program     = "LureGame",
		.title       = "Lure of the Temptress"
	}
};

static void RequestApplication(unsigned index,const char *file)
{
	ApplicationLoad *load = &application_loads[index];

	if(*load->application)
	{
		(*load->application)->show();

		if(file)(*load->application)->open_file(file);

		return;
	}
	if(file)
		lv_strlcpy(load->file,file,sizeof(load->file));
	if(!load->window)
	{
		for(unsigned i = 0;i < 4;i++)
			if(!app_windows[i].frame)
			{
				load->window = &app_windows[i];
				break;
			}

		if(!load->window) return;

		int width = index == 2 ? 720 : 540;
		int height = index == 2 ? 480 : 360;
		lv_obj_update_layout(dock);
		int bottom = lv_obj_get_y(dock) - 4;
		int top = LV_MIN(64, LV_MAX(28, bottom - 220));
		width = LV_MIN(width, ScreenWidth() - 32);
		height = LV_MIN(height, bottom - top);

		Window(load->window,load->title,LV_MIN(100,ScreenWidth()-width-8),top,width,height);
		lv_obj_add_event_cb(load->window->frame,Geometry,LV_EVENT_SIZE_CHANGED,load->window);
	}

	ShowApplicationWindow(load->window->content);

	if(load->loading)return;

	lv_obj_clean(load->window->content);
	Label(load->window->content,"Loading application...");
	load->loading = FileRequest(FILE_APP0+index,load->program);

	if(!load->loading)
		Label(load->window->content,"Not enough memory to load the application.");
}

static void FinishApplication(FileResult *result)
{
	unsigned index = result->job-FILE_APP0;
	ApplicationLoad *load = &application_loads[index];
	load->loading = 0;

	int hidden = lv_obj_has_flag(load->window->frame,LV_OBJ_FLAG_HIDDEN);

	if(result->entry)
	{
		application_window_override = load->window;
		*load->application = ((ApplicationEntry)result->entry)(&application_host);
		application_window_override = NULL;
	}
	if(!*load->application||(*load->application)->version!=APPLICATION_ABI)
	{
		*load->application = NULL;
		lv_obj_clean(load->window->content);
		Label(load->window->content,"Cannot load this application. Check that its program is installed.");
		uart_puts(load->program);uart_puts(": program load failed\r\n");

		return;
	}
	if(load->file[0])
	{
		(*load->application)->open_file(load->file);
		load->file[0] = 0;
	}
	if(!hidden)(*load->application)->show();
}

static void FileConsume(FileResult *r)
{
	if(r->job != FILE_OPERATION && r->generation != __atomic_load_n(&file_generation[r->job],__ATOMIC_ACQUIRE))
	{
		FreeVec(r);
		return;
	}
	if(r->kind == FILE_OPERATION_DONE)
	{
		FileOperationComplete(r);
	}
	else if(r->kind == FILE_APPLICATION)
	{
		FinishApplication(r);
	}
	else if(r->kind == FILE_ENTRY)
	{
		if(directory_count == directory_capacity)
		{
			size_t cap = directory_capacity ? directory_capacity * 2 : 32;

			if(cap < directory_capacity||cap > SIZE_MAX / sizeof(*directory_items))
			{
				directory_error = 1;
				FreeVec(r);
				return;
			}
			void *grown = lv_realloc(directory_items,cap*sizeof(*directory_items));

			if(!grown)
			{
				directory_error = 1;
				FreeVec(r);
				return;	
			}

			directory_items = grown;
			directory_capacity = cap;
		}
		DirectoryItem *item = lv_malloc(sizeof(*item));

		if(!item)
		{
			directory_error = 1;
			FreeVec(r);
			return;
		}

		memset(item,0,sizeof(*item));
		item->info       = r->info;
		item->x          = r->x;
		item->y          = r->y;
		item->positioned = r->positioned;
		directory_items[directory_count++] = item;
		wb_drawer_diagnostics[2]++;
		wb_drawer_diagnostics[5] = directory_count;

		if(!wb_drawer_timing[2])
			wb_drawer_timing[2] = FileTime();

	}
	else if(r->kind == FILE_ICON)
	{
		for(size_t i = 0;i < directory_count;i++)
			if(!strcmp(directory_items[i]->info.name,r->info.name))
			{
				DirectoryItem *item = directory_items[i];

				if(item->icon_priority>r->priority)break;

				wb_drawer_diagnostics[7]++;
				wb_drawer_diagnostics[8] = r->priority;

				if(item->icon)
				{
					lv_image_cache_drop(&item->image);
					FreeVec(item->icon);
				}

				item->icon          = r;
				item->icon_priority = r->priority;
				item->image         = (lv_image_dsc_t){
					.header = {
						.magic  = LV_IMAGE_HEADER_MAGIC,
						.cf     = LV_COLOR_FORMAT_ARGB8888,
						.w      = 32,
						.h      = 32,
						.stride = 128 
					},
					.data_size = 4096,
					.data      = r->data
				};
				for(size_t c = 0;c < icon_cell_count;c++)
					if(icon_cells[c].item == item)
					{
						icon_cells[c].source = NULL;
					}
				return;
			}

	}
	else if(r->kind == FILE_DEFAULT_ICON)
	{
		unsigned i = r->priority;

		if(default_icon_results[i])
		{
			lv_image_cache_drop(&default_icon_descriptors[i]);
			FreeVec(default_icon_results[i]);
		}

		default_icon_results[i] = r;
		default_icon_descriptors[i] = (lv_image_dsc_t) {
			.header = {
				.magic  = LV_IMAGE_HEADER_MAGIC,
				.cf     = LV_COLOR_FORMAT_ARGB8888,
				.w      = 32,
				.h      = 32,
				.stride = 128
			},
			.data_size = 4096,
			.data      = r->data
		};
		default_file_icons[i] = &default_icon_descriptors[i];

		return;
	}
	else if(r->kind == FILE_TEXT)
	{
		if(note_text)lv_textarea_set_text(note_text,(char *)r->data);

		wb_preview_timing[2] = FileTime();
		uart_puts("Workbench: preview loaded\r\n");
	}
	else if(r->kind == FILE_FINISHED)
	{
		wb_drawer_timing[3] = FileTime();
		directory_loading = 0;

		if(r->status)directory_error = 1;

		wb_drawer_diagnostics[4]++;
		uart_puts("Workbench: directory ");
		uart_puts(path);uart_puts("\r\n");
	}
	FreeVec(r);
}

void WB_DesktopPump(void)
{
	ApplyWindowGeometry();
	GridCollectRetired();

	/* Publish only after the empty window/loading state has reached scanout. */

	for(unsigned i = 0;i < FILE_JOB_COUNT;i++)
		if(file_pending[i] && file_pending_presented[i])
		{
			uint32_t h = __atomic_load_n(&file_request_head,__ATOMIC_RELAXED),t = __atomic_load_n(&file_request_tail,__ATOMIC_ACQUIRE);

			if(h - t < FILE_QUEUE_SIZE)
			{
				file_requests[h%FILE_QUEUE_SIZE] = file_pending[i];
				file_pending[i] = NULL;
				__atomic_store_n(&file_request_head,h + 1,__ATOMIC_RELEASE);
			}
		}
	while(operation_head)
	{
		uint32_t h = __atomic_load_n(&file_request_head,__ATOMIC_RELAXED),t = __atomic_load_n(&file_request_tail,__ATOMIC_ACQUIRE);

		if(h - t == FILE_QUEUE_SIZE)break;

		FileJob *job = operation_head;
		operation_head = job->next;

		if(!operation_head) operation_tail = NULL;

		job->next = NULL;
		file_requests[h%FILE_QUEUE_SIZE] = job;
		__atomic_store_n(&file_request_head,h+1,__ATOMIC_RELEASE);
	}

	int changed = 0;

	/* Batch small directory updates so large listings spend fewer frames
	 * repainting the grid and status. Keep each pass bounded for input. */

	for(unsigned i = 0;i < 16;i++)
	{
		FileResult *r = FileTake();

		if(!r)break;

		FileConsume(r);
		changed = 1;
	}

	if(changed && status_label && (FileTime() >= file_status_until||directory_error))
	{
		lv_label_set_text_fmt(status_label,"%u items%s",(unsigned)directory_count,directory_error ? " (read error)":directory_loading?" | Loading..." : " | Double-click to open");
	}
	GridDraw();
	DragTick();
}
