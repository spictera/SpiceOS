#include "apps/common/application.h"
#include "apps/common/runtime.h"
#include "libraries/dos_library.h"
#include "player.h"
#include "decoder.h"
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
	bool measured;
} Song;
static Song *songs;
static size_t song_capacity;
static unsigned song_count,selected,last_finished;
static lv_obj_t *position_label,*volume_slider;
static unsigned unmuted_gain = 75;
static SasosFSFileInfo_t *entries;
static size_t entries_capacity;
static char directory[64]="/";
static lv_obj_t *pause_label,*spectrum_canvas;
static void Pause(lv_event_t *event);
static _Alignas(16) uint32_t spectrum_pixels[176*84];

static void DrawSpectrum(uint32_t bands)
{
	static uint32_t previous = UINT32_MAX;
	if(bands == previous)return;
	previous = bands;
	for(unsigned y=0;y<84;y++)
		for(unsigned x=0;x<176;x++)
		{
			unsigned band = x/22;
			unsigned level = (bands>>(4*band))&15;
			unsigned segment = (83-y)/5;
			unsigned lit = x%22 < 19 && y%5 != 0 && segment < level;
			spectrum_pixels[y*176+x] = lit ? 0x16d34e : y%5 == 0 ? 0x131d29 : 0x05090f;
		}
	UI(lv_obj_invalidate)(spectrum_canvas);
}

static void RefreshPlaylist(void);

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
	if(callback == Pause) pause_label = label;

	UI(lv_obj_align)(label,LV_ALIGN_CENTER,0,0);

	if(callback) UI(lv_obj_add_event_cb)(button,callback,LV_EVENT_CLICKED,data);

	return button;
}

static const char *Name(const char *path)
{
	const char *slash = strrchr(path,'/');
	return slash?slash+1:path;
}

static int IsMod(const char *path)
{
	if(host && host->mime_type)
	{
		const char *type = host->mime_type(path);
		if(type && (!strcmp(type,"audio/x-mod") || !strcmp(type,"audio/mod"))) return 1;
	}
	size_t n=strlen(path);

	if(n < 4) return 0;

	const char *s = path + n - 4;

	return s[0] == '.' && (s[1] == 'm' || s[1] == 'M') && (s[2] == 'o' || s[2] == 'O') && (s[3] == 'd'||s[3] == 'D');
}

static void Select(lv_event_t *event)
{
	Song *song = UI(lv_event_get_user_data)(event);
	selected = song->index;RefreshPlaylist();
	UI(lv_label_set_text_fmt)(status,"Selected: %s",Name(songs[selected].path));
}

static void RefreshPlaylist(void)
{
	UI(lv_obj_clean)(playlist);
	unsigned known = 0;
	uint64_t total = 0;
	for (unsigned i = 0; i < song_count; i++)
		if (songs[i].seconds)
		{
			known++;
			total += songs[i].seconds;
		}

	if (song_count && known == song_count)
		UI(lv_label_set_text_fmt)(count_label,"%u tracks  |  %llu:%02u",song_count,
			(unsigned long long)(total/60),(unsigned)(total%60));
	else UI(lv_label_set_text_fmt)(count_label,"Playlist (%u)",song_count);

	for(unsigned i=0;i<song_count;i++)
	{
		songs[i].index = i;
		char label[96];
		unsigned seconds = songs[i].seconds;

		if (seconds)
			UI(lv_snprintf)(label,sizeof(label),"%02u  %.20s  %u:%02u",i+1,Name(songs[i].path),seconds/60,seconds%60);
		else UI(lv_snprintf)(label,sizeof(label),"%02u  %.20s  --:--",i+1,Name(songs[i].path));

		lv_obj_t *row = Button(playlist,label,UI(lv_pct)(100),Select,&songs[i]);

		if(i == selected) UI(lv_obj_set_style_bg_color)(row,Color(0xb7d6f2),0);
	}

}

static void AddSong(const char *path)
{
	if(!path||strlen(path) >= sizeof(songs[0].path))
	{
		UI(lv_label_set_text)(status,"Choose a .mod file with a path shorter than 64 bytes.");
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

		if(songs)FreeVec(songs);

		songs = grown;
		song_capacity = n;
	}

	selected = song_count++;
	strcpy(songs[selected].path,path);
	songs[selected].seconds = 0;
	songs[selected].measured = false;
	RefreshPlaylist();
	UI(lv_label_set_text_fmt)(status,"Added: %s",Name(path));
	host->log("MODPlayer: playlist added ");
	host->log(path);host->log("\r\n");
}

static void Play(lv_event_t *event)
{
	(void)event;

	if(!song_count)
	{
		UI(lv_label_set_text)(status,"Open MOD files to add them to the playlist.");
		return;
	}

	if(!ModPlayerPlay(songs[selected].path,selected))
		UI(lv_label_set_text)(status,"The audio worker is busy or unavailable.");
}

static void Stop(lv_event_t *event)
{
	(void)event;
	ModPlayerStop();
	UI(lv_label_set_text)(status,"Stopped");
}

static void OnClose(void)
{
	Stop(NULL);
}

static void RemoveSong(lv_event_t *event)
{
	(void)event;

	if(!song_count) return;

	ModPlayerStop();

	for(unsigned i = selected;i + 1 < song_count;i++) songs[i] = songs[i + 1];
	song_count--;

	if(selected && selected >= song_count) selected--;
	RefreshPlaylist();
	UI(lv_label_set_text)(status,"Removed from playlist");
}

static void Volume(lv_event_t *event)
{
	unsigned gain = UI(lv_slider_get_value)(UI(lv_event_get_target)(event));
	ModPlayerVolume(gain);
	UI(lv_label_set_text_fmt)(volume_label,"Volume: %u%%",gain);
	host->log(gain?"MODPlayer: volume changed\r\n":"MODPlayer: muted\r\n");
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
	ModPlayerVolume(gain);
	UI(lv_label_set_text_fmt)(volume_label,"Volume: %u%%",gain);
	host->log(gain?"ModPlayer: volume changed\r\n":"ModPlayer: muted\r\n");
}

static void Pause(lv_event_t *event)
{
	(void)event;
	ModPlayerPause();
}

static bool PlayerKey(uint32_t key, bool repeat)
{
	if (requester && !UI(lv_obj_has_flag)(requester, LV_OBJ_FLAG_HIDDEN)) return false;
	if (key == APP_MEDIA_PREVIOUS || key == APP_MEDIA_NEXT)
	{
		return !repeat && SkipDirection(key == APP_MEDIA_NEXT);
	}
	if (key != APP_MEDIA_PLAY_PAUSE) return false;
	if (!repeat)
	{
		unsigned state = ModPlayerGetStatus().state;
		if (state == MOD_PLAYING || state == MOD_PAUSED) ModPlayerPause();
		else if (state != MOD_LOADING) Play(NULL);
	}
	return true;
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

	for(unsigned i = 0;i < count;i++)
	{
		SasosFSFileInfo_t *entry = &entries[i];

		if(entry->is_directory||IsMod(entry->name))
		{
			char text[96];UI(lv_snprintf)(text,sizeof(text),"%s%s",entry->is_directory?"[Folder] ":"",entry->name);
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
		Label(requester,"Click MOD files to add them to the playlist.");

		file_list = Box(requester,UI(lv_pct)(100),80);

		UI(lv_obj_set_flex_grow)(file_list,1);
		UI(lv_obj_set_flex_flow)(file_list,LV_FLEX_FLOW_COLUMN);
		UI(lv_obj_set_style_pad_row)(file_list,4,0);
	}

	UI(lv_obj_remove_flag)(requester,LV_OBJ_FLAG_HIDDEN);
	UI(lv_obj_move_foreground)(requester);
	ReadDirectory();
}

#define MeasureDuration ModDurationSeconds
#include "apps/common/playlist_duration.inc"
#undef MeasureDuration

static void Poll(lv_timer_t *timer)
{
	(void)timer;
	UpdateDurations();
	ModPlayerStatus current=ModPlayerGetStatus();
	DrawSpectrum(current.state == MOD_PLAYING || current.state == MOD_PAUSED ? ModPlayerSpectrum() : 0);

	/* The clock displays whole seconds. Replacing the same label every
	 * 100 ms needlessly invalidates the GUI while audio is playing. */
	static ModPlayerStatus previous;
	static unsigned previous_seconds, previous_length;
	static int have_previous;
	unsigned seconds=current.frames/44100;
	unsigned length = current.track < song_count ? songs[current.track].seconds : 0;

	if(have_previous && previous.state == current.state &&
		previous.error == current.error && previous.track == current.track &&
		previous.serial == current.serial && previous_length == length &&
		(current.state!=MOD_PLAYING||previous_seconds==seconds))
		return;

	previous = current;
	previous_seconds = seconds;
	previous_length = length;
	have_previous = 1;

	UI(lv_label_set_text)(pause_label,current.state == MOD_PAUSED ? "Resume" : "Pause");

	if (length)
		UI(lv_label_set_text_fmt)(position_label,"Position  %u:%02u / %u:%02u", seconds/60,seconds%60,length/60,length%60);
	else UI(lv_label_set_text_fmt)(position_label,"Position  %u:%02u",seconds/60,seconds%60);
	if(current.state == MOD_PAUSED) UI(lv_label_set_text)(status,"Paused");
	else if(current.state == MOD_PLAYING)
	{
		UI(lv_label_set_text_fmt)(status,"Playing: %s  %u:%02u",current.track<song_count?Name(songs[current.track].path):"MOD",seconds/60,seconds%60);
	}
	else if(current.state==MOD_LOADING)
		UI(lv_label_set_text)(status,"Loading MOD file...");
	else if(current.state==MOD_ERROR)
	{
		const char *errors[] = {
			"",
			"Cannot read this MOD file.",
			"Invalid or unsupported MOD (use a 4-channel ProTracker module).",
			"Audio unavailable or busy. Stop the other player.",
			"Audio device stopped responding."
		};

		UI(lv_label_set_text)(status,current.error<5?errors[current.error]:"Playback failed.");
	}
	else if(current.state == MOD_FINISHED && current.serial != last_finished)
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
	if(!api||api->version != APPLICATION_ABI || api->size<sizeof(*api)) return NULL;

	host=api;

	dos=(DOSLibrary_t *) OpenLibrary(DOS_LIBRARY_NAME,DOS_LIBRARY_VERSION);

	root = host->window("MOD Player",480,360,OnClose);

	if(!root) return NULL;

	UI(lv_obj_set_style_pad_all)(root,10,0);
	UI(lv_obj_set_style_pad_row)(root,6,0);
	UI(lv_obj_set_flex_flow)(root,LV_FLEX_FLOW_COLUMN);

	status=Label(root,"Select a MOD file to play.");
	UI(lv_obj_set_width)(status,UI(lv_pct)(100));
	lv_obj_t *row = Box(root,UI(lv_pct)(100),120);
	UI(lv_obj_set_flex_grow)(row,1);
	UI(lv_obj_set_flex_flow)(row,LV_FLEX_FLOW_ROW);
	UI(lv_obj_remove_flag)(row,LV_OBJ_FLAG_SCROLLABLE);
	lv_obj_t *display = Box(row,194,UI(lv_pct)(100));
	UI(lv_obj_set_flex_flow)(display,LV_FLEX_FLOW_COLUMN);
	UI(lv_obj_remove_flag)(display,LV_OBJ_FLAG_SCROLLABLE);
	Label(display,"Spectrum");
	spectrum_canvas = UI(lv_canvas_create)(display);
	UI(lv_canvas_set_buffer)(spectrum_canvas,spectrum_pixels,176,84,LV_COLOR_FORMAT_XRGB8888);
	DrawSpectrum(0);
	lv_obj_t *list = Box(row,0,UI(lv_pct)(100));
	UI(lv_obj_set_flex_grow)(list,1);
	UI(lv_obj_set_flex_flow)(list,LV_FLEX_FLOW_COLUMN);
	count_label = Label(list,"Playlist (0)");
	lv_obj_t *files = Box(list,UI(lv_pct)(100),34);
	UI(lv_obj_set_flex_flow)(files,LV_FLEX_FLOW_ROW);
	UI(lv_obj_set_style_pad_column)(files,3,0);
	Button(files,"Add",56,Open,NULL);
	Button(files,"Remove",64,RemoveSong,NULL);
	playlist = Box(list,UI(lv_pct)(100),40);
	UI(lv_obj_set_flex_grow)(playlist,1);
	UI(lv_obj_set_flex_flow)(playlist,LV_FLEX_FLOW_COLUMN);
	UI(lv_obj_set_style_pad_row)(playlist,4,0);

	position_label = Label(root,"Position  0:00");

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
	if(dos) duration_worker_ready = AddTask(&duration_task,DurationWorker,duration_stack,sizeof(duration_stack),1);
	if(!ModPlayerInit(host->log)) UI(lv_label_set_text)(status,"Cannot create the audio worker.");

	UI(lv_timer_create)(Poll,100,NULL);

	if(dos)
	{
		DOSFile_t *demo=dos->OpenFile("/Music/demo.mod",DOS_MODE_READ);
		if(demo)
		{
			dos->CloseFile(demo);
			AddSong("/Music/demo.mod");
		}
	}

	host->log("MODPlayer: UI ready\r\n");
	if (host->media_keys) host->media_keys(root,PlayerKey);
	return &application;
}
