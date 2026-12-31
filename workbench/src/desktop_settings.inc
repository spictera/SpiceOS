/* Desktop-owned controls. Device/service state remains authoritative. */
static NetworkLibrary_t *network_settings;
static LocationLibrary_t *location_settings;
static IORequest_t mixer;
static int mixer_open;
static NetworkingRequest_t network_snapshot;
static LocationSettings_t location_snapshot;
static lv_obj_t *status_images[3],*settings_status;
static lv_obj_t *net_address_label,*net_mask_label,*net_status_label;
static lv_obj_t *net_enabled,*net_dhcp,*net_fields[4],*audio_slider,*audio_mute,*location_enabled,*location_manual,*location_fields[3];
static uint32_t indicator_pixels[4][24*24];
static lv_image_dsc_t indicator_art[4];
static int ReadSetting(const char *file,void *data,size_t size)
{
	if(!dos)return 0;

	DOSFile_t *f = dos->OpenFile(file,DOS_MODE_READ);
	if(!f)return 0;

	int64_t length = dos->SeekFile(f,0,2);
	dos->SeekFile(f,0,0);
	int ok = length == (int64_t)size && dos->ReadFile(f,data,size) == (int64_t)size;
	dos->CloseFile(f);

	return ok;
}

static int SaveSetting(const char *file,const void *data,size_t size)
{
	if(!dos||dos->library.version<DOS_REPLACE_LIBRARY_VERSION)return 0;

	dos->CreateDir("/ENVARC");
	dos->CreateDir("/ENVARC/sys");
	return dos->ReplaceFile(file,data,size) == DOS_OK;
}

static void UserSettingPath(char out[64],const char *name)
{
	/* AssociationsIdentify authenticated this desktop user. Reuse its suffix. */
	const char *id = strrchr(associations_path,'-');

	if(id)lv_snprintf(out,64,"/ENVARC/sys/%s%s",name,id);
	else out[0]=0;
}

/* Voice Control preferences: which desktop action each recognized command
 * runs. Kept in a fixed-size per-user record; defaults apply until saved.
 * The record itself lives beside the voice state in lvgl_desktop.c. */
static void VoicePrefsLoad(void)
{
	VoiceDefaultPrefs(&voice_prefs);
	voice_prefs_loaded = 1;
	voice_prefs_file_ok = 0;
	char name[64];
	UserSettingPath(name,"voice");
	if(!name[0]) return;
	VoicePrefsRecord saved;
	if(!ReadSetting(name,&saved,sizeof(saved)) || saved.magic != VOICE_PREFS_MAGIC) return;
	voice_prefs = saved;
	for(unsigned i = 0;i < VC_COUNT - 1;i++)
		if(voice_prefs.action[i] >= VOA_COUNT) voice_prefs.action[i] = (uint8_t)VoiceDefaultAction(i + 1);
	voice_prefs_file_ok = 1;
}
static int VoicePrefsSave(void)
{
	char name[64];
	UserSettingPath(name,"voice");
	if(!name[0]) return 0;
	voice_prefs.magic = VOICE_PREFS_MAGIC;
	voice_prefs_file_ok = SaveSetting(name,&voice_prefs,sizeof(voice_prefs));
	return voice_prefs_file_ok;
}

/* Gesture Control preferences: enable the camera gestures, link them to voice
 * control, restrict them to listed applications and bind them to tasks.
 * Fixed-size per-user record beside the voice record; defaults apply until
 * saved. */
static void GesturePrefsLoad(void)
{
	GestureDefaultPrefs(&gesture_prefs);
	gesture_prefs_loaded = 1;
	gesture_prefs_file_ok = 0;
	char name[64];
	UserSettingPath(name,"gesture");
	if(!name[0]) return;
	GesturePrefsRecord saved;
	if(!ReadSetting(name,&saved,sizeof(saved)) || saved.magic != GESTURE_PREFS_MAGIC) return;
	gesture_prefs = saved;
	for(unsigned i = 0;i < GS_COUNT;i++)
		if(gesture_prefs.task[i] >= GT_COUNT) gesture_prefs.task[i] = (uint8_t)GestureDefaultTask(i);
	gesture_prefs.app_mask &= (uint8_t)((1u << GA_COUNT) - 1u);
	gesture_prefs.enabled = gesture_prefs.enabled ? 1 : 0;
	gesture_prefs.voice_link = gesture_prefs.voice_link ? 1 : 0;
	gesture_prefs.apps_only = gesture_prefs.apps_only ? 1 : 0;
	gesture_prefs_file_ok = 1;
}
static int GesturePrefsSave(void)
{
	char name[64];
	UserSettingPath(name,"gesture");
	if(!name[0]) return 0;
	gesture_prefs.magic = GESTURE_PREFS_MAGIC;
	gesture_prefs_file_ok = SaveSetting(name,&gesture_prefs,sizeof(gesture_prefs));
	return gesture_prefs_file_ok;
}


static int MixerCall(unsigned command,uint64_t volume,uint64_t muted)
{
	if(!mixer_open)return -1;

	mixer.command = command;
	mixer.offset  = volume;
	mixer.length  = muted;

	return DoIO(&mixer);
}

static void IPText(char out[20],const uint8_t ip[4])
{
	lv_snprintf(out,20,"%u.%u.%u.%u",ip[0],ip[1],ip[2],ip[3]);
}

static void RefreshInterfaceRow(void)
{
	if(!net_address_label)return;

	int online = (network_snapshot.flags & NET_STATE_IPV4) != 0;
	char address[20] = "-";

	if(online)IPText(address,network_snapshot.config.address);
	if(strcmp(lv_label_get_text(net_address_label),address))
		lv_label_set_text(net_address_label,address);

	char mask[20] = "-";

	if(online)IPText(mask,network_snapshot.config.netmask);
	if(strcmp(lv_label_get_text(net_mask_label),mask))
		lv_label_set_text(net_mask_label,mask);

	const char *status = online ? "Online" : "Offline";
	if(strcmp(lv_label_get_text(net_status_label),status))
		lv_label_set_text(net_status_label,status);
}

static void RefreshStatus(lv_timer_t *timer)
{
	(void)timer;
	network_snapshot = (NetworkingRequest_t){.operation = NET_OP_GET_SETTINGS};
	int net = network_settings ? network_settings->Request(&network_snapshot) : NET_ENOTREADY;
	RefreshInterfaceRow();

	if(location_settings)location_settings->GetSettings(&location_snapshot);

	int sound = MixerCall(AUDIO_CMD_GET_MASTER,0,0);
	uint32_t colors[3] = {
		net||!(network_snapshot.flags&NET_SETTING_ENABLED) ? 0x888888 : network_snapshot.flags&NET_STATE_IPV4 ? 0 : 0x9c6900,
		sound||mixer.length||!mixer.offset ? 0x888888 : 0,
		!location_snapshot.enabled ? 0x888888 : location_snapshot.has_manual_fix ? 0 : 0x9c6900
	};
	for(unsigned i = 0;i < 3;i++)if(status_images[i])
	{
		if(i == 1)
		{
			const lv_image_dsc_t *art = &indicator_art[sound||mixer.length||!mixer.offset ? 3 : 1];
			if(lv_image_get_src(status_images[i]) != art)
				lv_image_set_src(status_images[i],art);
		}

		lv_color_t color = lv_color_hex(colors[i]);
		if(!lv_color_eq(lv_obj_get_style_image_recolor(status_images[i],LV_PART_MAIN),color))
			lv_obj_set_style_image_recolor(status_images[i],color,0);
	}
}

static void SystemSettingsLoad(void)
{
	network_settings = (NetworkLibrary_t *)OpenLibrary(NETWORK_LIBRARY_NAME,NETWORK_LIBRARY_VERSION);
	location_settings = (LocationLibrary_t *)OpenLibrary(LOCATION_LIBRARY_NAME,LOCATION_LIBRARY_VERSION);
	mixer_open = OpenDevice(AUDIO_DEVICE_NAME,AUDIO_CONTROL_UNIT,&mixer,0)==0;
	struct {
		uint32_t magic, flags;
		NetworkIPv4Config_t config;
	} net;

	if(network_settings && ReadSetting("/ENVARC/sys/network.prefs",&net,sizeof(net)) && net.magic == 0x4e455431)
	{
		NetworkingRequest_t r = {
			.operation = NET_OP_SET_SETTINGS,
			.flags     = net.flags,
			.config    = net.config
		};
		network_settings->Request(&r);
	}

	char name[64];
	UserSettingPath(name,"audio");
	struct {uint32_t magic,volume,muted;} sound;

	if(name[0] && ReadSetting(name,&sound,sizeof(sound)) && sound.magic == 0x41554431)
		MixerCall(AUDIO_CMD_SET_MASTER,sound.volume,sound.muted);

	UserSettingPath(name,"location");
	struct {uint32_t magic;LocationSettings_t value;} loc;

	if(location_settings && name[0] && ReadSetting(name,&loc,sizeof(loc)) && loc.magic == 0x4c4f4331)
		location_settings->SetSettings(&loc.value);
	VoicePrefsLoad();
	GesturePrefsLoad();
}

static lv_obj_t *SettingsLabel(const char *text)
{
	lv_obj_t *o = Label(pref_panel,text);
	lv_obj_set_width(o,lv_pct(100));
	return o;
}

static lv_obj_t *SettingField(lv_obj_t *group,const char *title,const char *value)
{
	lv_obj_t *row = PreferenceRow(group,title);
	lv_obj_t *field = lv_textarea_create(row);
	lv_textarea_set_one_line(field,true);
	lv_textarea_set_text(field,value);
	lv_obj_set_width(field,172);
	AssociationFieldStyle(field);

	return field;
}

static lv_obj_t *SettingSwitch(lv_obj_t *group,const char *title,int checked)
{
	lv_obj_t *sw=lv_checkbox_create(group);lv_checkbox_set_text(sw,title);
	lv_obj_set_style_pad_all(sw,5,0);lv_obj_set_style_pad_column(sw,6,0);
	lv_obj_set_style_bg_color(sw,lv_color_white(),LV_PART_INDICATOR);
	lv_obj_set_style_bg_color(sw,lv_color_hex(accent),LV_PART_INDICATOR|LV_STATE_CHECKED);
	lv_obj_set_style_bg_image_src(sw,LV_SYMBOL_OK,LV_PART_INDICATOR|LV_STATE_CHECKED);
	lv_obj_set_style_text_color(sw,lv_color_white(),LV_PART_INDICATOR|LV_STATE_CHECKED);
	lv_obj_set_style_bg_opa(sw,LV_OPA_COVER,LV_PART_INDICATOR);
	lv_obj_set_style_border_width(sw,1,LV_PART_INDICATOR);
	lv_obj_set_style_border_color(sw,lv_color_hex(0x333333),LV_PART_INDICATOR);

	if(checked)lv_obj_add_state(sw,LV_STATE_CHECKED);

	return sw;
}

static void ApplyNetwork(lv_event_t *e)
{
	(void)e;
	NetworkingRequest_t r = {.operation = NET_OP_SET_SETTINGS};

	if(lv_obj_has_state(net_enabled,LV_STATE_CHECKED))
		r.flags |= NET_SETTING_ENABLED;
	if(lv_obj_has_state(net_dhcp,LV_STATE_CHECKED))
		r.flags |= NET_SETTING_DHCP;

	uint8_t *dest[] = {
		r.config.address,
		r.config.netmask,
		r.config.gateway,
		r.config.dns
	};

	if(!(r.flags&NET_SETTING_DHCP))
	{
		for(unsigned i = 0;i < 4;i++)
			if(!WB_ParseIPv4(lv_textarea_get_text(net_fields[i]),dest[i]))
			{
				lv_label_set_text(settings_status,"Enter four IPv4 numbers (0-255), separated by dots.");
				return;
			}

		if(!WB_ValidIPv4Config(&r.config))
		{
			lv_label_set_text(settings_status,"Check the address, contiguous netmask, gateway subnet and DNS.");
			return;
		}
	}

	int result = network_settings ? network_settings->Request(&r) : NET_ENOTREADY;

	if(result)
	{
		lv_label_set_text_fmt(settings_status,"Network change failed (%d). Administrator access is required; busy lookups must finish first.",result);
		return;
	}

	struct {
		uint32_t magic,flags;
		NetworkIPv4Config_t config;
	} saved = {
		0x4e455431,
		r.flags,
		r.config
	};
	int ok = SaveSetting("/ENVARC/sys/network.prefs",&saved,sizeof(saved));
	lv_label_set_text(settings_status,ok ? "Network settings applied and saved." : "Network settings applied for this session; saving failed.");
	uart_puts("Workbench: network settings applied\r\n");
	RefreshStatus(NULL);
}

static void NetworkPanel(void)
{
	RefreshStatus(NULL);
	lv_obj_t *interfaces = PreferenceGroup("Interfaces");
	static const char *columns[] = {
		"Device",
		"Unit",
		"IP address",
		"Netmask",
		"Status"
	};

	static const int widths[] = {61,30,79,86,48};
	lv_obj_t *table = Box(interfaces,lv_pct(100),LV_SIZE_CONTENT,0xffffff);
	lv_obj_set_flex_flow(table,LV_FLEX_FLOW_COLUMN);
	lv_obj_add_flag(table,LV_OBJ_FLAG_SCROLLABLE);
	lv_obj_set_scroll_dir(table,LV_DIR_HOR);
	spiceos_style_bevel(table,true);

	lv_obj_t *row = PreferenceRow(table,NULL);
	lv_obj_set_width(row,312);
	lv_obj_set_style_pad_column(row,2,0);
	for(unsigned i = 0;i < sizeof(widths) / sizeof(widths[0]);i++)
	{
		lv_obj_t *label=Label(row,columns[i]);
		lv_obj_set_width(label,widths[i]);
		lv_label_set_long_mode(label,LV_LABEL_LONG_DOT);
	}
	row = PreferenceRow(table,NULL);
	lv_obj_set_width(row,312);
	lv_obj_set_style_pad_column(row,2,0);
	const char *values[] = {"virtio-net","0","","",""};
	lv_obj_t *cells[5];
	for(unsigned i = 0;i < sizeof(cells) / sizeof(cells[0]);i++)
	{
		cells[i] = Label(row,values[i]);
		lv_obj_set_width(cells[i],widths[i]);
		lv_label_set_long_mode(cells[i],LV_LABEL_LONG_DOT);
	}
	net_address_label = cells[2];
	net_mask_label = cells[3];
	net_status_label = cells[4];
	RefreshInterfaceRow();

	lv_obj_t *configuration = PreferenceGroup("Interface Configuration");
	net_enabled = SettingSwitch(configuration,"Enable network",network_snapshot.flags&NET_SETTING_ENABLED);
	net_dhcp = SettingSwitch(configuration,"Automatic configuration (DHCP)",network_snapshot.flags&NET_SETTING_DHCP);
	const char *names[] = {
		"IP address",
		"Netmask",
		"Gateway",
		"Primary DNS"
	};
	const uint8_t *ip[]={network_snapshot.config.address,network_snapshot.config.netmask,network_snapshot.config.gateway,network_snapshot.config.dns};
	for(unsigned i = 0;i < 4;i++)
	{
		char text[20];
		IPText(text,ip[i]);
		net_fields[i] = SettingField(configuration,names[i],text);
	}

	Button(pref_panel,"Apply and save",180,ApplyNetwork,NULL);
	settings_status = SettingsLabel(network_snapshot.flags&NET_STATE_IPV4 ? "IPv4 configured. Black: configured; amber: waiting; grey: disabled/unavailable.":"No IPv4 address. Grey: disabled/unavailable; amber: waiting for configuration.");
}

static void ApplyAudio(lv_event_t *e)
{
	(void)e;
	uint32_t volume = (uint32_t)lv_slider_get_value(audio_slider) * 65536 / 100;
	uint32_t muted = lv_obj_has_state(audio_mute,LV_STATE_CHECKED);

	if(MixerCall(AUDIO_CMD_SET_MASTER,volume,muted))
	{
		lv_label_set_text(settings_status,"Audio device is unavailable.");
		return;
	}

	struct {uint32_t magic,volume,muted;} saved={0x41554431,volume,muted};
	char name[64];
	UserSettingPath(name,"audio");
	lv_label_set_text(settings_status,name[0] && SaveSetting(name,&saved,sizeof(saved)) ? "Master audio applied and saved." : "Master audio applied for this session; saving failed.");
	uart_puts("Workbench: master audio applied\r\n");
	RefreshStatus(NULL);
}

static void AudioPanel(void)
{
	RefreshStatus(NULL);
	lv_obj_t *hardware = PreferenceGroup("Audio Hardware");
	Label(PreferenceRow(hardware,"Audio unit"),mixer_open ? "AC97 master output" : "Unavailable");
	lv_obj_t *mixing = PreferenceGroup("Hardware Mixing & Volume");
	audio_mute = SettingSwitch(mixing,"Mute output",mixer_open&&mixer.length);
	audio_slider = lv_slider_create(PreferenceRow(mixing,"Master gain"));
	lv_obj_set_size(audio_slider,180,16);
	lv_obj_set_style_bg_opa(audio_slider,LV_OPA_COVER,0);
	lv_obj_set_style_bg_color(audio_slider,lv_color_hex(0xb2b2b2),0);
	lv_obj_set_style_bg_color(audio_slider,lv_color_hex(accent),LV_PART_INDICATOR);
	lv_obj_set_style_bg_opa(audio_slider,LV_OPA_COVER,LV_PART_INDICATOR);
	lv_obj_set_style_bg_opa(audio_slider,LV_OPA_COVER,LV_PART_KNOB);
	lv_obj_set_style_bg_color(audio_slider,lv_color_hex(0x333333),LV_PART_KNOB);
	lv_obj_set_style_pad_all(audio_slider,4,LV_PART_KNOB);
	lv_slider_set_range(audio_slider,0,100);
	lv_slider_set_value(audio_slider,mixer_open ? mixer.offset * 100 / 65536 : 0,LV_ANIM_OFF);
	Button(pref_panel,"Apply and save",180,ApplyAudio,NULL);
	settings_status = SettingsLabel("Grey with a cross: muted or unavailable. Black: output enabled.");

	if(!mixer_open)
	{
		lv_obj_add_state(audio_mute,LV_STATE_DISABLED);
		lv_obj_add_state(audio_slider,LV_STATE_DISABLED);
	}
}

static int ParseCoordinate(const char *text,int32_t limit,int32_t *out)
{
	int negative = 0;

	if(*text == '-'||*text == '+')
	{
		negative = *text == '-';
		text++;
	}

	int64_t whole = 0,fraction = 0,scale = 100000;
	unsigned digits = 0;
	while(*text >= '0' && *text <= '9')
	{
		whole = whole * 10 + (*text++ - '0');

		if(++digits > 3) return 0;
	}
	if(!digits)return 0;
	if(*text == '.')
	{
		text++;
		unsigned count = 0;
		while(*text >= '0' && *text <= '9')
		{
			if(++count > 6) return 0;

			fraction += (*text++ - '0') *scale;
			scale /= 10;
		}
		if(!count)return 0;
	}
	int64_t value = whole * 1000000 + fraction;

	if(*text||value > limit)return 0;

	*out = negative ? -value : value;

	return 1;
}

static void CoordinateText(char text[24],int32_t value)
{
	uint32_t abs = value < 0 ? -(int64_t)value : value;
	lv_snprintf(text,24,"%s%u.%06u",value < 0 ? "-" : "",abs / 1000000,abs%1000000);
}

static void ApplyLocation(lv_event_t *e)
{
	(void)e;
	LocationSettings_t value = {
		.enabled        = lv_obj_has_state(location_enabled,LV_STATE_CHECKED),
		.has_manual_fix = lv_obj_has_state(location_manual,LV_STATE_CHECKED)
	};
	const char *accuracy = lv_textarea_get_text(location_fields[2]);
	uint64_t meters = 0;
	for(const char *p = accuracy;*p;p++)
	{
		if(*p < '0'||*p > '9'||meters > UINT32_MAX / 10)
		{
			lv_label_set_text(settings_status,"Enter a positive accuracy in meters.");
			return;
		}

		meters = meters * 10 + (*p - '0');
	}

	if(!*accuracy||!meters||meters > UINT32_MAX||!ParseCoordinate(lv_textarea_get_text(location_fields[0]),90000000,&value.latitude_microdegrees)||!ParseCoordinate(lv_textarea_get_text(location_fields[1]),180000000,&value.longitude_microdegrees))
	{
		lv_label_set_text(settings_status,"Latitude: -90 to 90. Longitude: -180 to 180. Accuracy: positive meters.");

		return;
	}

	value.accuracy_meters = meters;

	if(!location_settings||location_settings->SetSettings(&value))
	{
		lv_label_set_text(settings_status,"Could not apply location settings.");

		return;
	}
	
	struct {uint32_t magic;LocationSettings_t value;} saved={0x4c4f4331,value};
	char name[64];
	UserSettingPath(name,"location");
	lv_label_set_text(settings_status,name[0] && SaveSetting(name,&saved,sizeof(saved)) ? "Location settings saved. Manual locations are labelled as user supplied." : "Location applied for this session; saving failed.");
	uart_puts("Workbench: location settings applied\r\n");
	RefreshStatus(NULL);
}

static void LocationPanel(void)
{
	RefreshStatus(NULL);
	lv_obj_t *service = PreferenceGroup("Location Services");
	location_enabled = SettingSwitch(service,"Enable location services",location_snapshot.enabled);
	lv_obj_t *manual = PreferenceGroup("Manual Location");
	location_manual = SettingSwitch(manual,"Use my manual location",location_snapshot.has_manual_fix);
	char text[24];
	CoordinateText(text,location_snapshot.latitude_microdegrees);
	location_fields[0] = SettingField(manual,"Latitude",text);
	CoordinateText(text,location_snapshot.longitude_microdegrees);
	location_fields[1] = SettingField(manual,"Longitude",text);
	lv_snprintf(text,sizeof(text),"%u",location_snapshot.accuracy_meters?location_snapshot.accuracy_meters:1000);
	location_fields[2] = SettingField(manual,"Accuracy (m)",text);
	Button(pref_panel,"Apply and save",180,ApplyLocation,NULL);
	settings_status = SettingsLabel("Grey: disabled. Amber: enabled, no location. Black: manual location available.");
}

static void StatusClick(lv_event_t *e)
{
	unsigned index = (unsigned)(uintptr_t)lv_event_get_user_data(e);
	OpenPrefs(NULL);
	Panel(index);
	uart_puts(index == 6 ? "Workbench: network panel opened\r\n" : index == 7 ? "Workbench: audio panel opened\r\n" : "Workbench: location panel opened\r\n");
}

static void PixelRect(unsigned icon,int x,int y,int w,int h)
{
	for(int b = y;b < y + h;b++)
		for(int a = x;a < x + w;a++)
			if(a >= 0 && a < 24 && b >= 0 && b < 24)
				indicator_pixels[icon][b * 24 + a] = 0xff000000;
}

static void CreateStatusIndicators(lv_obj_t *bar)
{
	PixelRect(0,5,2,14,10);
	PixelRect(0,7,4,10,6);
	PixelRect(0,11,12,2,5);
	PixelRect(0,3,17,18,2);
	PixelRect(0,3,17,3,5);
	PixelRect(0,18,17,3,5);

	for(unsigned i = 1;i <= 3;i+=2)
	{
		PixelRect(i,3,9,5,7);
		for(int x = 8;x < 14;x++)
			PixelRect(i,x,9-(x-8),1,7+(x-8)*2);
	}

	PixelRect(1,17,7,2,11);
	PixelRect(1,20,10,2,5);

	for(int i = 0;i < 8;i++)
	{
		PixelRect(3,15+i,8+i,1,1);
		PixelRect(3,22-i,8+i,1,1);
	}

	for(int y = 2;y < 17;y++)
		for(int x = 5;x < 19;x++)
		{
			int dx = x - 12,dy = y - 9;

			if(dx * dx + dy * dy <= 49 && dx * dx + dy * dy >= 16) PixelRect(2,x,y,1,1);
		}

	for(int y = 14;y < 23;y++)
			PixelRect(2,9+(y-14)/3,y,6-2*((y-14)/3),1);

	for(unsigned i = 0;i < 4;i++)
		indicator_art[i] = (lv_image_dsc_t){
			.header = {
				.magic  = LV_IMAGE_HEADER_MAGIC,
				.cf     = LV_COLOR_FORMAT_ARGB8888,
				.w      = 24,
				.h      = 24,
				.stride = 96
			},
			.data_size = sizeof(indicator_pixels[i]),
			.data      = (const uint8_t *)indicator_pixels[i]
		};

	for(unsigned i = 0;i < 3;i++)
	{
		lv_obj_t *button = lv_button_create(bar);
		lv_obj_remove_style_all(button);
		lv_obj_set_size(button,36,28);
		lv_obj_align(button,LV_ALIGN_RIGHT_MID,-(int)(2-i)*38-6,0);
		lv_obj_add_event_cb(button,StatusClick,LV_EVENT_CLICKED,(void *)(uintptr_t)(6+i));
		status_images[i] = lv_image_create(button);
		lv_image_set_src(status_images[i],&indicator_art[i]);
		lv_obj_center(status_images[i]);
		lv_obj_set_style_image_recolor_opa(status_images[i],LV_OPA_COVER,0);
	}

	RefreshStatus(NULL);
	lv_timer_create(RefreshStatus,2000,NULL);
}
