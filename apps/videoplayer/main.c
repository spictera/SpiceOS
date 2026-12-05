#include "apps/common/application.h"
#include "apps/common/runtime.h"
#include "libraries/dos_library.h"
#include "player.h"
#include <exec/execbase.h>
#include <proto/exec.h>

#define UI(name) (host->ui.name)

static const ApplicationHost *host;
static DOSLibrary_t *dos;
static lv_obj_t *root,*playlist,*status,*volume_label,*requester,*file_list,*path_label,*count_label;
typedef struct Song
{
	char path[64];
	unsigned index, seconds;
} Song;

static Song *songs;
static size_t song_capacity;
static unsigned song_count,selected,last_finished;
static lv_obj_t *position_label,*volume_slider;
static unsigned unmuted_gain = 75;
static SasosFSFileInfo_t *entries;
static size_t entries_capacity;
static char directory[64]="/Videos";
static void RefreshPlaylist(void);
static lv_obj_t *canvas,*pause_label,*viewport,*format_label,*progress;
static bool fullscreen;
static bool displayed_frame;
static void Pause(lv_event_t *event);
static _Alignas(4096) uint32_t canvas_pixels[VIDEO_WIDTH*VIDEO_HEIGHT];

static lv_color_t Color(unsigned hex)
{
	return UI(lv_color_hex)(hex);
}

static lv_obj_t *Label(lv_obj_t *parent,const char *text)
{
	lv_obj_t *label = UI(lv_label_create)(parent);
	UI(lv_label_set_text)(label,text);
	return label;
}

static lv_obj_t *Box(lv_obj_t *parent,int width,int height)
{
	lv_obj_t *box=UI(lv_obj_create)(parent);
	UI(lv_obj_set_size)(box,width,height);
	UI(lv_obj_set_style_pad_all)(box,4,0);
	return box;
}

static lv_obj_t *Button(lv_obj_t *parent,const char *text,int width,lv_event_cb_t callback,void *data)
{
	lv_obj_t *button = UI(lv_button_create)(parent);

	UI(lv_obj_set_size)(button,width,30);
	UI(lv_obj_set_style_bg_color)(button,Color(0xe5ebf2),0);
	UI(lv_obj_set_style_bg_opa)(button,LV_OPA_COVER,0);
	UI(lv_obj_set_style_bg_color)(button,Color(0x7aa8d6),LV_STATE_PRESSED);
	UI(lv_obj_set_style_border_width)(button,1,0);
	UI(lv_obj_set_style_border_color)(button,Color(0x8798a8),0);
	UI(lv_obj_set_style_radius)(button,3,0);
	UI(lv_obj_set_style_text_color)(button,Color(0x172536),0);

	lv_obj_t *label = Label(button,text);

	if(callback == Pause)pause_label = label;

	UI(lv_obj_align)(label,LV_ALIGN_CENTER,0,0);

	if(callback) UI(lv_obj_add_event_cb)(button,callback,LV_EVENT_CLICKED,data);

	return button;
}

static const char *Name(const char *path)
{
	const char *slash = strrchr(path,'/');
	return slash?slash+1:path;
}

static int IsVideo(const char *path)
{
	if(host && host->mime_type)
	{
		const char *type = host->mime_type(path);
		if(type && (!strcmp(type,"video/mpeg") || !strcmp(type,"video/x-mpeg"))) return 1;
	}
	size_t n = strlen(path);
	const char *s;

	if(n >= 4)
	{
		s = path + n - 4;
		if(s[0] == '.' && (s[1]|32) == 'm' && (s[2]|32) == 'p' && (s[3]|32) == 'g') return 1;
	}
	if(n >= 5)
	{
		s = path + n - 5;
		if(s[0] == '.' && (s[1]|32) == 'm' && (s[2]|32) == 'p' && (s[3]|32) == 'e' && (s[4]|32) == 'g') return 1;
	}
	return 0;
}

static void Select(lv_event_t *event)
{
	Song *song = UI(lv_event_get_user_data)(event);
	selected = song->index;
	RefreshPlaylist();
	UI(lv_label_set_text_fmt)(status,"Selected: %s",Name(songs[selected].path));
}

static void RefreshPlaylist(void)
{
	UI(lv_obj_clean)(playlist);
	unsigned known=0, total=0;
	for (unsigned i=0;i<song_count;i++)
		if (songs[i].seconds) { known++; total+=songs[i].seconds; }
	if (song_count && known==song_count)
		UI(lv_label_set_text_fmt)(count_label,"%u tracks  |  %u:%02u",song_count,total/60,total%60);
	else UI(lv_label_set_text_fmt)(count_label,"Playlist (%u)",song_count);

	for(unsigned i=0;i<song_count;i++)
	{
		songs[i].index = i;
		char label[96];
		unsigned seconds = songs[i].seconds;
		if (seconds)
			UI(lv_snprintf)(label,sizeof(label),"%02u  %.18s  %u:%02u",i+1,Name(songs[i].path),seconds/60,seconds%60);
		else UI(lv_snprintf)(label,sizeof(label),"%02u  %.18s  --:--",i+1,Name(songs[i].path));
		lv_obj_t *row = Button(playlist,label,UI(lv_pct)(100),Select,&songs[i]);
		if(i == selected) UI(lv_obj_set_style_bg_color)(row,Color(0xb7d6f2),0);
	}
}

static void AddSong(const char *path)
{
	if(!path||strlen(path) >= sizeof(songs[0].path))
	{
		UI(lv_label_set_text)(status,"Choose a .mpg or .mpeg file with a path shorter than 64 bytes.");
		return;
	}

	for(unsigned i = 0;i < song_count;i++)
		if(!strcmp(path,songs[i].path))
		{
			selected = i;
			RefreshPlaylist();
			return;
		}

	if(song_count == song_capacity)
	{
		size_t n = song_capacity ? song_capacity * 2 : 32;

		if(n < song_capacity||n > SIZE_MAX / sizeof(*songs))
		{
			UI(lv_label_set_text)(status,"Not enough memory for the playlist.");
			return;
		}
		Song *grown = AllocVec(n*sizeof(*grown),MEMF_CLEAR);

		if(!grown)
		{
			UI(lv_label_set_text)(status,"Not enough memory for the playlist.");
			return;
		}

		for(unsigned i = 0;i < song_count;i++) grown[i] = songs[i];

		if(songs) FreeVec(songs);

		songs = grown;
		song_capacity = n;
	}

	selected = song_count++;
	songs[selected].seconds = 0;
	strcpy(songs[selected].path,path);
	RefreshPlaylist();
	UI(lv_label_set_text_fmt)(status,"Added: %s",Name(path));
	host->log("VideoPlayer: playlist added ");
	host->log(path);host->log("\r\n");
}

static void Play(lv_event_t *event)
{
	(void)event;

	if(!song_count)
	{
		UI(lv_label_set_text)(status,"Open MPEG-1 files to add them to the playlist.");
		return;
	}

	if(!VideoPlayerPlay(songs[selected].path,selected))
		UI(lv_label_set_text)(status,"The video worker is busy or unavailable.");
}

static void Stop(lv_event_t *event)
{
	(void)event;
	VideoPlayerStop();
	UI(lv_label_set_text)(status,"Stopped");
}

static void SetFullscreen(bool enabled)
{
	if (fullscreen == enabled) return;
	fullscreen = enabled;
	host->video_view(viewport, canvas, enabled);
}

static void Fullscreen(lv_event_t *event)
{
	(void)event;
	SetFullscreen(!fullscreen);
}

static bool SkipDirection(bool next);

static bool PlayerKey(uint32_t key, bool repeat)
{
	if (requester && !UI(lv_obj_has_flag)(requester, LV_OBJ_FLAG_HIDDEN)) return false;
	if (key == LV_KEY_ESC && fullscreen)
	{
		if (!repeat) SetFullscreen(false);
		return true;
	}
	if (key == APP_MEDIA_PREVIOUS || key == APP_MEDIA_NEXT)
	{
		return !repeat && SkipDirection(key == APP_MEDIA_NEXT);
	}
	if (key != ' ' && key != APP_MEDIA_PLAY_PAUSE) return fullscreen;
	if (!repeat)
	{
		unsigned state = VideoPlayerGetStatus().state;
		if (state == VIDEO_PLAYING || state == VIDEO_PAUSED) VideoPlayerPause();
		else if (key == APP_MEDIA_PLAY_PAUSE && state != VIDEO_LOADING) Play(NULL);
	}
	return true;
}

static void OnClose(void)
{
	SetFullscreen(false);
	Stop(NULL);
}

static void RemoveSong(lv_event_t *event)
{
	(void)event;

	if(!song_count) return;

	VideoPlayerStop();

	for(unsigned i = selected;i + 1 < song_count;i++) songs[i] = songs[i + 1];
	song_count--;

	if(selected && selected >= song_count) selected--;
	RefreshPlaylist();
	UI(lv_label_set_text)(status,"Removed from playlist");
}

static void Volume(lv_event_t *event)
{
	unsigned gain = UI(lv_slider_get_value)(UI(lv_event_get_target)(event));
	VideoPlayerVolume(gain);
	UI(lv_label_set_text_fmt)(volume_label,"Volume: %u%%",gain);
	host->log(gain?"VideoPlayer: volume changed\r\n":"VideoPlayer: muted\r\n");
}

static bool SkipDirection(bool next)
{
	if(!song_count || (next ? selected + 1 >= song_count : !selected))return false;
	if(next)selected++;
	else selected--;
	RefreshPlaylist();
	Play(NULL);
	return true;
}

static void Skip(lv_event_t *event)
{
	SkipDirection(UI(lv_event_get_user_data)(event) != NULL);
}

static void Mute(lv_event_t *event)
{
	(void)event;
	unsigned gain = UI(lv_slider_get_value)(volume_slider);
	if(gain)unmuted_gain = gain;
	gain = gain ? 0 : unmuted_gain;
	UI(lv_slider_set_value)(volume_slider,gain,LV_ANIM_OFF);
	VideoPlayerVolume(gain);
	UI(lv_label_set_text_fmt)(volume_label,"Volume: %u%%",gain);
	host->log(gain?"VideoPlayer: volume changed\r\n":"VideoPlayer: muted\r\n");
}

static int Join(char out[64],const char *name)
{
	int n=UI(lv_snprintf)(out,64,"%s%s%s",directory,strcmp(directory,"/")?"/":"",name);
	return n>=0&&n<64;
}

static void ReadDirectory(void);
static void File(lv_event_t *event)
{
	SasosFSFileInfo_t *entry = UI(lv_event_get_user_data)(event);
	char path[64];

	if(!Join(path,entry->name))
	{
		UI(lv_label_set_text)(status,"File path is too long.");
		return;
	}

	if(entry->is_directory)
	{
		strcpy(directory,path);
		ReadDirectory();
	}
	else
		AddSong(path);
}

static void ReadDirectory(void)
{
	UI(lv_obj_clean)(file_list);
	UI(lv_label_set_text)(path_label,directory);
	DOSDirectory_t *dir=dos?dos->OpenDir(directory):NULL;

	if(!dir)
	{
		Label(file_list,"Cannot read this directory.");
		return;
	}

	unsigned count = 0;
	int result;
	for(;;)
	{
		if(count == entries_capacity)
		{
			size_t n = entries_capacity ? entries_capacity * 2 : 32;

			if(n < entries_capacity||n > SIZE_MAX / sizeof(*entries))
			{
				UI(lv_label_set_text)(status,"Not enough memory for this directory.");
				break;
			}

			SasosFSFileInfo_t *grown = AllocVec(n*sizeof(*grown),MEMF_ANY);

			if(!grown)
			{
				UI(lv_label_set_text)(status,"Not enough memory for this directory.");
				break;
			}

			for(unsigned i = 0;i < count;i++) grown[i] = entries[i];

			if(entries) FreeVec(entries);

			entries = grown;
			entries_capacity = n;
		}
		result=dos->ReadDir(dir,&entries[count]);if(result!=1)break;count++;
	}
	for(unsigned i=0;i<count;i++)
	{
		SasosFSFileInfo_t *entry = &entries[i];

		if(entry->is_directory||IsVideo(entry->name))
		{
			char text[96];
			UI(lv_snprintf)(text,sizeof(text),"%s%s",entry->is_directory?"[Folder] ":"",entry->name);
			Button(file_list,text,UI(lv_pct)(100),File,entry);
		}
	}

	dos->CloseDir(dir);
}

static void Up(lv_event_t *event)
{
	(void)event;
	char *slash = strrchr(directory,'/');
	if(slash && slash != directory)
		*slash = 0;
	else
		strcpy(directory,"/");
	ReadDirectory();
}

static void CloseRequester(lv_event_t *event)
{
	(void)event;
	UI(lv_obj_add_flag)(requester,LV_OBJ_FLAG_HIDDEN);
}

static void Open(lv_event_t *event)
{
	(void)event;
	if(!requester)
	{
		requester = Box(root,UI(lv_pct)(100),UI(lv_pct)(100));
		UI(lv_obj_add_flag)(requester,LV_OBJ_FLAG_FLOATING);
		UI(lv_obj_set_pos)(requester,0,0);
		UI(lv_obj_set_style_bg_color)(requester,Color(0xf4f7fa),0);
		UI(lv_obj_set_style_text_color)(requester,Color(0x172536),0);
		UI(lv_obj_set_style_bg_opa)(requester,LV_OPA_COVER,0);
		UI(lv_obj_set_style_border_width)(requester,2,0);
		UI(lv_obj_set_style_border_color)(requester,Color(0x2869ac),0);
		UI(lv_obj_set_flex_flow)(requester,LV_FLEX_FLOW_COLUMN);

		lv_obj_t *bar = Box(requester,UI(lv_pct)(100),36);

		UI(lv_obj_remove_flag)(bar,LV_OBJ_FLAG_SCROLLABLE);
		UI(lv_obj_set_flex_flow)(bar,LV_FLEX_FLOW_ROW);
		Button(bar,"Up",42,Up,NULL);

		path_label = Label(bar,directory);

		UI(lv_obj_set_flex_grow)(path_label,1);
		Button(bar,"Done",64,CloseRequester,NULL);
		Label(requester,"Click MPEG files to add them to the playlist.");

		file_list = Box(requester,UI(lv_pct)(100),80);

		UI(lv_obj_set_flex_grow)(file_list,1);
		UI(lv_obj_set_flex_flow)(file_list,LV_FLEX_FLOW_COLUMN);
		UI(lv_obj_set_style_pad_row)(file_list,4,0);
	}

	UI(lv_obj_remove_flag)(requester,LV_OBJ_FLAG_HIDDEN);
	UI(lv_obj_move_foreground)(requester);
	ReadDirectory();
}

static void Pause(lv_event_t *e)
{
	(void)e;
	VideoPlayerPause();
}

static void Poll(lv_timer_t *timer)
{
	(void)timer;
	VideoPlayerStatus current=VideoPlayerGetStatus();

	if(current.state != VIDEO_PAUSED && current.state != VIDEO_STOPPED &&
		(fullscreen || !UI(lv_obj_has_flag)(UI(lv_obj_get_parent)(root),LV_OBJ_FLAG_HIDDEN)) &&
		(!requester||UI(lv_obj_has_flag)(requester,LV_OBJ_FLAG_HIDDEN)))
	{
		unsigned token;
		const uint32_t *frame=VideoPlayerAcquireFrame(&token);

		if(frame)
		{
			/* Keep LVGL's draw buffer and image descriptor stable. The GUI
			 * copies the owned slot, then releases it before repainting. */
			for (unsigned i = 0; i < VIDEO_WIDTH * VIDEO_HEIGHT; i++)
				canvas_pixels[i] = frame[i];
			VideoPlayerReleaseFrame(token);
			host->video_present(canvas,canvas_pixels,VIDEO_WIDTH,VIDEO_HEIGHT);
			if (!displayed_frame)
			{
				displayed_frame = true;
				host->log("VideoPlayer: first frame displayed\r\n");
			}
		}
	}

	/* The clock displays whole seconds. Replacing the same label every
	 * 100 ms needlessly invalidates the GUI while audio is playing. */
	static VideoPlayerStatus previous;
	static unsigned previous_seconds;
	static int have_previous;
	unsigned seconds=current.frames/44100;

	if(have_previous && previous.state == current.state &&
		previous.error == current.error && previous.track == current.track &&
		previous.serial == current.serial &&
		(current.state != VIDEO_PLAYING||previous_seconds == seconds))
		return;

	previous = current;
	previous_seconds = seconds;
	have_previous = 1;
	UI(lv_label_set_text)(pause_label,current.state==VIDEO_PAUSED?"Resume":"Pause");
	unsigned length = current.duration;
	if (current.state == VIDEO_PLAYING && current.track < song_count && length && songs[current.track].seconds != length)
	{
		songs[current.track].seconds = length;
		RefreshPlaylist();
	}
	if (current.state == VIDEO_PLAYING && current.width)
	{
		UI(lv_label_set_text_fmt)(format_label,"MPEG-1  |  %u x %u  |  %u.%02u fps  |  %u.%02u:1  |  MP2 %u Hz",
			current.width,current.height,current.fps100/100,current.fps100%100,
			current.aspect100/100,current.aspect100%100,current.rate);
	}
	if (length && current.state != VIDEO_LOADING)
		UI(lv_label_set_text_fmt)(position_label,"Position  %u:%02u / %u:%02u",seconds/60,seconds%60,length/60,length%60);
	else UI(lv_label_set_text_fmt)(position_label,"Position  %u:%02u",seconds/60,seconds%60);
	UI(lv_slider_set_value)(progress,length ? (int32_t)((uint64_t)LV_MIN(seconds,length)*1000/length) : 0,LV_ANIM_OFF);

	if(current.state == VIDEO_PLAYING)
	{
		UI(lv_label_set_text_fmt)(status,"Playing: %s  %u:%02u",current.track<song_count?Name(songs[current.track].path):"MPEG",seconds/60,seconds%60);
	}
	else if(current.state==VIDEO_PAUSED) UI(lv_label_set_text)(status,"Paused");
	else if(current.state==VIDEO_LOADING)
		UI(lv_label_set_text)(status,"Loading MPEG file...");
	else if(current.state==VIDEO_ERROR)
	{
		const char *errors[] = {
			"",
			"Cannot read this MPEG file.",
			"Use MPEG-1 + MP2 (.mpg/.mpeg), up to 720x576 and 8 MiB.",
			"Audio unavailable or busy. Stop the other player.",
			"Audio device stopped responding."
		};

		UI(lv_label_set_text)(status,current.error<5?errors[current.error]:"Playback failed.");
	}
	else if(current.state == VIDEO_FINISHED && current.serial != last_finished)
	{
		last_finished = current.serial;
		if(current.track + 1 < song_count)
		{
			selected = current.track + 1;
			RefreshPlaylist();
			Play(NULL);
		}
		else
			UI(lv_label_set_text)(status,"Playlist finished");
	}
}

static void Show(void)
{
	host->show_window(root);
}

static void OpenFile(const char *path)
{
	Show();
	AddSong(path);
}

static const Application application = {
	APPLICATION_ABI,
	Show,
	OpenFile,
	OnClose
};

const Application *app_main(const ApplicationHost *api)
{
	if(!api||api->version != APPLICATION_ABI || api->size<sizeof(*api)||!api->video_view||!api->media_keys||!api->video_present) return NULL;

	host=api;

	dos=(DOSLibrary_t *) OpenLibrary(DOS_LIBRARY_NAME,DOS_LIBRARY_VERSION);

	root = host->window("Video Player",720,480,OnClose);

	if(!root) return NULL;

	UI(lv_obj_set_style_pad_all)(root,10,0);
	UI(lv_obj_set_style_pad_row)(root,4,0);
	UI(lv_obj_set_style_bg_color)(root,Color(0x222f46),0);
	UI(lv_obj_set_style_text_color)(root,Color(0xe8effa),0);
	UI(lv_obj_remove_flag)(root,LV_OBJ_FLAG_SCROLLABLE);
	UI(lv_obj_set_flex_flow)(root,LV_FLEX_FLOW_COLUMN);

	lv_obj_t *heading=Box(root,UI(lv_pct)(100),38);
	UI(lv_obj_set_flex_flow)(heading,LV_FLEX_FLOW_ROW);
	UI(lv_obj_remove_flag)(heading,LV_OBJ_FLAG_SCROLLABLE);
	status=Label(heading,"Select an MPEG-1 file to play.");
	UI(lv_obj_set_flex_grow)(status,1);
	Button(heading,"Fullscreen",88,Fullscreen,NULL);
	format_label=Label(root,"MPEG-1 / MP2");
	UI(lv_obj_set_width)(format_label,UI(lv_pct)(100));
	lv_obj_t *row=Box(root,UI(lv_pct)(100),144);
	UI(lv_obj_set_flex_grow)(row,1);
	UI(lv_obj_set_style_pad_all)(row,0,0);
	UI(lv_obj_set_flex_flow)(row,LV_FLEX_FLOW_ROW);
	UI(lv_obj_remove_flag)(row,LV_OBJ_FLAG_SCROLLABLE);
	lv_obj_t *screen=viewport=Box(row,UI(lv_pct)(62),UI(lv_pct)(100));
	UI(lv_obj_set_style_bg_color)(screen,Color(0),0);
	UI(lv_obj_set_style_bg_opa)(screen,LV_OPA_COVER,0);
	UI(lv_obj_remove_flag)(screen,LV_OBJ_FLAG_SCROLLABLE);
	canvas=UI(lv_canvas_create)(screen);
	UI(lv_canvas_set_buffer)(canvas,canvas_pixels,VIDEO_WIDTH,VIDEO_HEIGHT,LV_COLOR_FORMAT_XRGB8888);
	UI(lv_obj_align)(canvas,LV_ALIGN_CENTER,0,0);
	host->video_view(viewport,canvas,false);
	host->media_keys(root,PlayerKey);
	lv_obj_t *list=Box(row,0,UI(lv_pct)(100));
	UI(lv_obj_set_flex_grow)(list,1);
	UI(lv_obj_set_flex_flow)(list,LV_FLEX_FLOW_COLUMN);
	count_label=Label(list,"Playlist (0)");
	lv_obj_t *files=Box(list,UI(lv_pct)(100),34);
	UI(lv_obj_set_flex_flow)(files,LV_FLEX_FLOW_ROW);
	UI(lv_obj_set_style_pad_column)(files,3,0);
	Button(files,"Add",56,Open,NULL);
	Button(files,"Remove",64,RemoveSong,NULL);
	playlist=Box(list,UI(lv_pct)(100),40);
	UI(lv_obj_set_flex_grow)(playlist,1);
	UI(lv_obj_set_flex_flow)(playlist,LV_FLEX_FLOW_COLUMN);
	UI(lv_obj_set_style_pad_row)(playlist,4,0);

	position_label = Label(root,"Position  0:00");
	progress = UI(lv_slider_create)(root);
	UI(lv_slider_set_range)(progress,0,1000);
	UI(lv_obj_set_size)(progress,UI(lv_pct)(100),5);
	UI(lv_obj_set_style_bg_color)(progress,Color(0x334869),0);
	UI(lv_obj_set_style_bg_opa)(progress,LV_OPA_COVER,0);
	UI(lv_obj_set_style_bg_color)(progress,Color(0x67b8ff),LV_PART_INDICATOR);
	UI(lv_obj_set_style_bg_opa)(progress,LV_OPA_COVER,LV_PART_INDICATOR);
	UI(lv_obj_remove_flag)(progress,LV_OBJ_FLAG_CLICKABLE);

	lv_obj_t *controls=Box(root,UI(lv_pct)(100),36);
	UI(lv_obj_remove_flag)(controls,LV_OBJ_FLAG_SCROLLABLE);
	UI(lv_obj_set_flex_flow)(controls,LV_FLEX_FLOW_ROW);
	UI(lv_obj_set_style_pad_column)(controls,5,0);
	Button(controls,"|<",42,Skip,NULL);
	Button(controls,"Play",62,Play,NULL);
	Button(controls,"Pause",72,Pause,NULL);
	Button(controls,"Stop",62,Stop,NULL);
	Button(controls,">|",42,Skip,(void *)1);
	Button(controls,"Mute",62,Mute,NULL);
	lv_obj_t *vol = Box(root,UI(lv_pct)(100),38);

	UI(lv_obj_remove_flag)(vol,LV_OBJ_FLAG_SCROLLABLE);
	UI(lv_obj_set_flex_flow)(vol,LV_FLEX_FLOW_ROW);
	UI(lv_obj_set_style_pad_column)(vol,10,0);

	volume_label = Label(vol,"Volume: 75%");
	lv_obj_t *slider = volume_slider = UI(lv_slider_create)(vol);

	UI(lv_obj_set_size)(slider,240,12);
	UI(lv_slider_set_range)(slider,0,100);
	UI(lv_slider_set_value)(slider,75,LV_ANIM_OFF);
	UI(lv_obj_set_style_bg_color)(slider,Color(0xa8b3bf),0);
	UI(lv_obj_set_style_bg_opa)(slider,LV_OPA_COVER,0);
	UI(lv_obj_set_style_bg_color)(slider,Color(0x2869ac),LV_PART_INDICATOR);
	UI(lv_obj_set_style_bg_opa)(slider,LV_OPA_COVER,LV_PART_INDICATOR);
	UI(lv_obj_set_style_bg_color)(slider,Color(0xf5f5f5),LV_PART_KNOB);
	UI(lv_obj_set_style_bg_opa)(slider,LV_OPA_COVER,LV_PART_KNOB);
	UI(lv_obj_set_style_pad_all)(slider,5,LV_PART_KNOB);
	UI(lv_obj_set_style_radius)(slider,LV_RADIUS_CIRCLE,LV_PART_KNOB);
	UI(lv_obj_add_event_cb)(slider,Volume,LV_EVENT_VALUE_CHANGED,NULL);
	if(!VideoPlayerInit(host->log)) UI(lv_label_set_text)(status,"Cannot create the video worker.");

	/* Present the latest decoded frame without replaying an old backlog. */
	UI(lv_timer_create)(Poll,16,NULL);

	if(dos)
	{
		DOSFile_t *demo=dos->OpenFile("/Videos/demo.mpg",DOS_MODE_READ);
		if(demo)
		{
			dos->CloseFile(demo);
			AddSong("/Videos/demo.mpg");
		}
	}

	host->log("VideoPlayer: UI ready\r\n");return &application;
}
