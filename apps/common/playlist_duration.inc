/* Exactly one query is in flight. The UI owns the playlist and matches a
 * completed query by path, so adding or removing rows cannot invalidate it. */
enum { 
	DURATION_IDLE, 
	DURATION_PENDING, 
	DURATION_READY 
};
static volatile uint32_t duration_state;
static Task_t duration_task = { .tc_Name = "player.duration" };
static _Alignas(16) uint8_t duration_stack[65536];
static char duration_path[sizeof(songs[0].path)];
static unsigned duration_result;
static bool duration_worker_ready;

static unsigned ReadDuration(const char *path)
{
	DOSFile_t *file = dos->OpenFile(path, DOS_MODE_READ);
	if (!file) return 0;
	int64_t size = dos->SeekFile(file,0,2);
	uint8_t *bytes = NULL;
	if (size > 0 && (uint64_t)size <= SIZE_MAX && !dos->SeekFile(file,0,0))
		bytes = AllocVec((size_t)size,MEMF_ANY);
	size_t done = 0;
	while (bytes && done < (size_t)size)
	{
		size_t count = (size_t)size - done;
		if (count > 65536) count = 65536;
		int64_t read = dos->ReadFile(file,bytes + done,count);
		if (read <= 0) break;
		done += (size_t)read;
	}
	dos->CloseFile(file);
	uint64_t seconds = done && done == (size_t)size ? MeasureDuration(bytes,done) : 0;
	if (bytes) FreeVec(bytes);
	return seconds <= UINT32_MAX ? (unsigned)seconds : 0;
}

static void DurationWorker(void)
{
	for (;;)
	{
		uint32_t state = __atomic_load_n(&duration_state,__ATOMIC_ACQUIRE);
		if (state != DURATION_PENDING)
		{
			WaitWord(&duration_state,state);
			continue;
		}
		duration_result = ReadDuration(duration_path);
		__atomic_store_n(&duration_state,DURATION_READY,__ATOMIC_RELEASE);
	}
}

static void UpdateDurations(void)
{
	if (!duration_worker_ready) return;
	uint32_t state = __atomic_load_n(&duration_state,__ATOMIC_ACQUIRE);
	if (state == DURATION_PENDING) return;
	if (state == DURATION_READY)
	{
		for (unsigned i = 0; i < song_count; i++)
		{
			if (strcmp(songs[i].path,duration_path)) continue;
			songs[i].measured = true;
			songs[i].seconds = duration_result;
			RefreshPlaylist();
			break;
		}
		__atomic_store_n(&duration_state,DURATION_IDLE,__ATOMIC_RELEASE);
	}
	for (unsigned i = 0; i < song_count; i++)
	{
		if (songs[i].measured) continue;
		strcpy(duration_path,songs[i].path);
		__atomic_store_n(&duration_state,DURATION_PENDING,__ATOMIC_RELEASE);
		WakeWord(&duration_state,1);
		return;
	}
}
