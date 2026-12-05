/* Background filesystem mutations. UI-owned snapshots contain no widget pointers. */
enum {
	FILE_OP_LAYOUT = 1,
	FILE_OP_MOVE   = 2
};

static int FileJoin(char out[64],const char *parent,const char *name)
{
	size_t p = strlen(parent),n = strlen(name);
	int slash = p && parent[p-1]!='/';

	if(p + slash + n >= 64)return 0;

	memcpy(out,parent,p);

	if(slash)out[p++]='/';

	memcpy(out + p,name,n + 1);
	return 1;
}

static void *FileLayoutRead(const char *parent,size_t *size)
{
	*size = 0;
	char name[64];

	if(!FileJoin(name,parent,WB_LAYOUT_NAME))return NULL;

	DOSFile_t *file = dos->OpenFile(name,DOS_MODE_READ);

	if(!file)return NULL;

	int64_t length = dos->SeekFile(file,0,2);
	dos->SeekFile(file,0,0);
	void *data = NULL;

	if(length >= 24 && (uint64_t)length < SIZE_MAX)
	{
		data = AllocVec(length,MEMF_ANY);

		if(data&&dos->ReadFile(file,data,length)!=length)
		{
			FreeVec(data);
			data = NULL;
		}
	}
	dos->CloseFile(file);

	if(data && !WB_LayoutValid(data,length))
	{
		FreeVec(data);
		data = NULL;
	}
	if(data)*size = length;

	return data;
}

static void FileLayoutFor(FileResult *r,const void *layout)
{
	if(!layout)return;

	const WB_LayoutHeader *h = layout;
	const WB_IconPosition *p = (const WB_IconPosition *)(h + 1);
	for(uint32_t i = 0;i < h->count;i++)
		if(!strcmp(p[i].name,r->info.name))
		{
			r->x          = p[i].x;
			r->y          = p[i].y;
			r->positioned = 1;
			return;
		}
}

static int FileLayoutSave(const FileJob *job)
{
	if(job->bytes%sizeof(WB_IconPosition))return DOS_EINVAL;

	const WB_IconPosition *patch = job->payload;
	size_t count = job->bytes / sizeof(*patch),old_size;
	for(size_t i = 0;i < count;i++)
		if(!WB_PositionValid(&patch[i]))return DOS_EINVAL;

	void *old = FileLayoutRead(job->path,&old_size);
	size_t old_count = old ? ((WB_LayoutHeader *)old)->count : 0;

	if(count > UINT32_MAX - old_count||(old_count + count) > (SIZE_MAX - 24) / 72)
	{
		if(old)FreeVec(old);
		return DOS_ENOSPC;
	}

	size_t capacity = 24 + (old_count + count) * 72;
	WB_LayoutHeader *data = AllocVec(capacity,MEMF_CLEAR);

	if(!data)
	{
		if(old)FreeVec(old);
		return DOS_ENOSPC;
	}

	WB_IconPosition *records = (WB_IconPosition *)(data+1);
	size_t used = old_count;

	if(old_count)memcpy(records,(WB_LayoutHeader *)old + 1,old_count * 72);
	if(old)FreeVec(old);

	for(size_t i = 0;i < count;i++)
	{
		size_t j = 0;
		while(j < used && strcmp(records[j].name,patch[i].name))
			j++;
		records[j] = patch[i];

		if(j == used)used++;
	}
	memcpy(data->magic,"WBICON1",8);
	data->version  = 1;
	data->count    = used;
	size_t size = 24 + used * 72;
	data->checksum = WB_LayoutChecksum(data,size);
	char file[64];
	int result = FileJoin(file,job->path,WB_LAYOUT_NAME) ? dos->ReplaceFile(file,data,size) : DOS_E2BIG;
	FreeVec(data);

	return result;
}

static int FileExists(const char *name)
{
	DOSFile_t *file = dos->OpenFile(name,DOS_MODE_READ);

	if(file)
	{
		dos->CloseFile(file);

		return 1;
	}

	DOSDirectory_t *dir = dos->OpenDir(name);

	if(dir)
	{
		dos->CloseDir(dir);

		return 1;
	}

	return 0;
}

static void FileNumber(char out[24],uint64_t n)
{
	char reverse[24];
	unsigned len = 0;
	do
	{
		reverse[len++] = '0' + n%10;
		n /= 10;
	} while(n);
	for(unsigned i = 0;i < len;i++) out[i] = reverse[len - i - 1];
	out[len] = 0;
}

static int FileChosenDestination(const SasosFSMove_t *roots,size_t count,const char *name)
{
	for(size_t i = 0;i < count;i++)
		if(!strcmp(roots[i].destination,name))
			return 1;

	return 0;
}

static int FileMoveGroup(const FileJob *job,FileResult *reply)
{
	if(dos->library.version<DOS_MOVE_LIBRARY_VERSION||job->bytes%72)return DOS_ENOTSUP;

	size_t count = job->bytes / 72;

	if(!count||count > SIZE_MAX / 3 / sizeof(SasosFSMove_t)) return DOS_EINVAL;

	const WB_IconPosition *items = job->payload;
	int trash = !strcmp(job->destination,"/Trash");

	if(trash)
	{
		int result = dos->CreateDir("/Trash");

		if(result && result != DOS_EEXIST) return result;
	}

	SasosFSMove_t *moves = AllocVec(count * 3 * sizeof(*moves),MEMF_CLEAR);

	if(!moves)return DOS_ENOSPC;

	SasosFSMove_t *roots = (SasosFSMove_t *)reply->data;
	size_t used = 0;
	int result = DOS_OK;
	for(size_t i = 0;i < count;i++)
	{
		char base[64];
		memcpy(base,items[i].name,64);

		if(!FileJoin(roots[i].source,job->path,base)||!FileJoin(roots[i].destination,job->destination,base))
		{
			result = DOS_E2BIG;
			break;
		}
		if(!strcmp(roots[i].source,"/Trash"))
		{
			result = DOS_EINVAL;
			break;
		}
		if(trash)
		{
			uint64_t suffix = 0;
			while(FileExists(roots[i].destination)||FileChosenDestination(roots,i,roots[i].destination))
			{
				char number[24];
				FileNumber(number,++suffix);
				size_t a = strlen(items[i].name),b = strlen(number);

				if(a + b + 2 >= 64)
				{
					result = DOS_E2BIG;
					break;
				}

				memcpy(base,items[i].name,a);
				base[a++] = '~';
				memcpy(base + a,number,b + 1);

				if(!FileJoin(roots[i].destination,job->destination,base))
				{
					result = DOS_E2BIG;
					break;
				}
			}
			if(result)break;
		}
		moves[used++] = roots[i];
		for(unsigned side = 0;side < 2;side++)
		{
			SasosFSMove_t metadata = {0};
			const char *extension = side ? ".icon" : ".info";
			size_t a = strlen(roots[i].source),b = strlen(roots[i].destination);

			if(a + 5 >= 64)continue;

			memcpy(metadata.source,roots[i].source,a);
			memcpy(metadata.source+a,extension,6);

			if(FileExists(metadata.source))
			{
				if(b + 5 >= 64)
				{
					result = DOS_E2BIG;
					break;
				}

				memcpy(metadata.destination,roots[i].destination,b);
				memcpy(metadata.destination+b,extension,6);
				moves[used++] = metadata;
			}
		}
		if(result)break;
	}
	if(!result) result = dos->MovePaths(moves,used);

	FreeVec(moves);
	return result;
}

static void FileOperation(const FileJob *job)
{
	size_t count = job->bytes / 72;

	if(count > SIZE_MAX / sizeof(SasosFSMove_t))return;

	FileResult *r = FileAllocate(job,FILE_OPERATION_DONE,job->operation == FILE_OP_MOVE ? count * sizeof(SasosFSMove_t) : 0);

	if(!r)return;

	memcpy(r->info.name,job->path,64);
	r->priority  = job->operation;
	r->info.size = count;
	r->status    = job->operation == FILE_OP_LAYOUT ? FileLayoutSave(job) : FileMoveGroup(job,r);
	FileSend(job,r);
}

static void FileDisposeJob(FileJob *job)
{
	if(job->payload)FreeVec(job->payload);
	FreeVec(job);
}

static void FilePumpOperation(void)
{
	uint32_t t = __atomic_load_n(&file_request_tail,__ATOMIC_RELAXED),h = __atomic_load_n(&file_request_head,__ATOMIC_ACQUIRE);

	if(t == h)return;

	FileJob *job = file_requests[t%FILE_QUEUE_SIZE];

	if(job->kind != FILE_OPERATION)return;

	__atomic_store_n(&file_request_tail,t + 1,__ATOMIC_RELEASE);
	FileOperation(job);
	FileDisposeJob(job);
}
