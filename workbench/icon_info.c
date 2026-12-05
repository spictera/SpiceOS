#include "icon_info.h"

#define ICON_SIDE     32u
#define ICON_CACHE    8
#define ICON_FILE_MAX 12288u

static uint8_t file_bytes[ICON_FILE_MAX];

struct IconCache {
	char key[SASOS_FS_MAX_PATH + 1];
	uint32_t pixels[ICON_SIDE * ICON_SIDE];
	uint8_t used;
};

static struct IconCache cache[ICON_CACHE];
static uint8_t cache_next;
static const uint32_t *warm_image[7];

static int TextEnds(const char *text, const char *suffix)
{
	size_t text_length = 0;
	size_t suffix_length = 0;
	if (!text || !suffix) 
	{
		return 0;
	}
	while (text[text_length]) 
	{
		text_length++;
	}
	while (suffix[suffix_length]) 
	{
		suffix_length++;
	}
	if (suffix_length > text_length) 
	{
		return 0;
	}
	for (size_t index = 0; index < suffix_length; index++) 
	{
		if (text[text_length - suffix_length + index] != suffix[index]) 
		{
			return 0;
		}
	}
	return 1;
}

static void CopyText(char *destination, size_t capacity, const char *source)
{
	size_t index = 0;
	if (!capacity) 
	{
		return;
	}
	if (source) 
	{
		while (source[index] && index + 1 < capacity) 
		{
			destination[index] = source[index];
			index++;
		}
	}
	destination[index] = '\0';
}

static int SameText(const char *left, const char *right)
{
	if (!left || !right) 
	{
		return 0;
	}
	while (*left && *left == *right) 
	{
		left++;
		right++;
	}
	return *left == *right;
}

static uint32_t ReadBig32(const uint8_t *bytes)
{
	return ((uint32_t)bytes[0] << 24) | ((uint32_t)bytes[1] << 16) |
		((uint32_t)bytes[2] << 8) | bytes[3];
}

static int ReadFileBytes(DOSLibrary_t *dos, const char *path,
	uint32_t *length)
{
	DOSFile_t *file = dos->OpenFile(path, DOS_MODE_READ);
	if (!file) {
		return 0;
	}

	int64_t count = dos->ReadFile(file, file_bytes, sizeof(file_bytes));
	dos->CloseFile(file);

	if (count <= 0 || count > (int64_t)sizeof(file_bytes)) 
	{
		return 0;
	}

	*length = (uint32_t)count;
	return 1;
}

static int InflateStored(const uint8_t *source, uint32_t source_length,
	uint8_t *destination, uint32_t destination_length, uint32_t *produced)
{
	uint32_t cursor = 2;
	uint32_t out = 0;

	if (source_length < 6 || source[0] != 0x78) 
	{
		return 0;
	}

	for (;;) 
	{
		uint32_t stored;
		uint32_t complement;
		int final;

		if (cursor >= source_length) 
		{
			return 0;
		}

		final = source[cursor] & 1;

		if (((source[cursor] >> 1) & 3) != 0) 
		{
			return 0;
		}

		cursor++;

		if (cursor + 4 > source_length) 
		{
			return 0;
		}

		stored = (uint32_t)source[cursor] | ((uint32_t)source[cursor + 1] << 8);
		complement = (uint32_t)source[cursor + 2] | ((uint32_t)source[cursor + 3] << 8);
		cursor += 4;

		if ((stored ^ 0xffffu) != complement || cursor + stored > source_length ||
			out + stored > destination_length) 
		{
			return 0;
		}

		for (uint32_t index = 0; index < stored; index++) 
		{
			destination[out++] = source[cursor++];
		}

		if (final) 
		{
			*produced = out;
			return 1;
		}
	}
}

static int DecodePng(const uint8_t *bytes, uint32_t length, uint32_t *pixels)
{
	uint8_t inflated[ICON_SIDE * (1 + ICON_SIDE * 4)];
	uint8_t idat[ICON_FILE_MAX];
	uint32_t idat_length = 0;
	uint32_t cursor      = 8;
	uint32_t width       = 0;
	uint32_t height      = 0;
	uint32_t channels    = 0;
	uint32_t produced    = 0;
	uint32_t stride;

	if (length < 8 || bytes[0] != 0x89 || bytes[1] != 'P' || bytes[2] != 'N' || bytes[3] != 'G') 
	{
		return 0;
	}

	while (cursor + 12 <= length) 
	{
		uint32_t chunk = ReadBig32(bytes + cursor);
		const uint8_t *type = bytes + cursor + 4;
		const uint8_t *data = bytes + cursor + 8;

		if (cursor + 12 + chunk > length) 
		{
			return 0;
		}
		if (type[0] == 'I' && type[1] == 'H' && type[2] == 'D' && type[3] == 'R') 
		{
			if (chunk < 13 || data[8] != 8 || data[10] || data[11] || data[12]) 
			{
				return 0;
			}

			width  = ReadBig32(data);
			height = ReadBig32(data + 4);

			if (width != ICON_SIDE || height != ICON_SIDE) 
			{
				return 0;
			}
			if (data[9] == 6) 
			{
				channels = 4;
			} 
			else if (data[9] == 2) 
			{
				channels = 3;
			} 
			else 
			{
				return 0;
			}
		} 
		else if (type[0] == 'I' && type[1] == 'D' && type[2] == 'A' && type[3] == 'T') 
		{
			if (idat_length + chunk > sizeof(idat)) 
			{
				return 0;
			}
			for (uint32_t index = 0; index < chunk; index++) 
			{
				idat[idat_length++] = data[index];
			}
		} 
		else if (type[0] == 'I' && type[1] == 'E' && type[2] == 'N' && type[3] == 'D') 
		{
			break;
		}
		cursor += 12 + chunk;
	}
	if (!channels || !idat_length || !InflateStored(idat, idat_length, inflated, sizeof(inflated), &produced)) 
	{
		return 0;
	}

	stride = 1 + ICON_SIDE * channels;

	if (produced != ICON_SIDE * stride) 
	{
		return 0;
	}

	for (uint32_t row = 0; row < ICON_SIDE; row++) 
	{
		const uint8_t *scan = inflated + row * stride;

		if (scan[0] != 0) 
		{
			return 0;
		}

		for (uint32_t column = 0; column < ICON_SIDE; column++) 
		{
			const uint8_t *sample = scan + 1 + column * channels;
			uint32_t alpha = channels == 4 ? sample[3] : 255;
			uint32_t color = 0;

			if (alpha) 
			{
				color = 0xff000000u | ((uint32_t)sample[0] << 16) |
					((uint32_t)sample[1] << 8) | sample[2];
			}

			pixels[row * ICON_SIDE + column] = color;
		}
	}
	return 1;
}

static int FindAttribute(const uint8_t *bytes, uint32_t length, const char *name, char *value, size_t capacity)
{
	size_t name_length = 0;

	while (name[name_length]) 
	{
		name_length++;
	}

	for (uint32_t index = 0; index + name_length + 2 < length; index++) 
	{
		uint32_t cursor;
		size_t out = 0;
		int match = 1;

		for (size_t step = 0; step < name_length; step++) 
		{
			if (bytes[index + step] != (uint8_t)name[step]) 
			{
				match = 0;
				break;
			}
		}
		if (!match || bytes[index + name_length] != '=' ||
			bytes[index + name_length + 1] != '"') 
		{
			continue;
		}

		cursor = index + (uint32_t)name_length + 2;

		while (cursor < length && bytes[cursor] != '"') 
		{
			if (out + 1 >= capacity) 
			{
				return 0;
			}

			value[out++] = (char)bytes[cursor++];
		}
		if (cursor >= length || !out) 
		{
			return 0;
		}

		value[out] = '\0';
		return 1;
	}
	return 0;
}

static struct IconCache *CacheSlot(const char *key)
{
	for (uint8_t index = 0; index < ICON_CACHE; index++) 
	{
		if (cache[index].used && SameText(cache[index].key, key)) 
		{
			return &cache[index];
		}
	}
	for (uint8_t index = 0; index < ICON_CACHE; index++) 
	{
		if (!cache[index].used) 
		{
			cache_next = (uint8_t)(index + 1);
			return &cache[index];
		}
	}

	struct IconCache *slot = &cache[cache_next % ICON_CACHE];
	cache_next = (uint8_t)((cache_next + 1) % ICON_CACHE);
	slot->used = 0;

	return slot;
}

static const uint32_t *LoadPng(DOSLibrary_t *dos, const char *path)
{
	uint32_t length = 0;
	struct IconCache *slot;
	for (uint8_t index = 0; index < ICON_CACHE; index++) 
	{
		if (cache[index].used && SameText(cache[index].key, path)) 
		{
			return cache[index].pixels;
		}
	}
	if (!ReadFileBytes(dos, path, &length)) 
	{
		return 0;
	}

	slot = CacheSlot(path);

	if (!DecodePng(file_bytes, length, slot->pixels)) 
	{
		return 0;
	}

	CopyText(slot->key, sizeof(slot->key), path);
	slot->used = 1;

	return slot->pixels;
}

static const uint32_t *LoadInfo(DOSLibrary_t *dos, const char *path)
{
	uint32_t length = 0;
	char href[48];
	char image[SASOS_FS_MAX_PATH + 1];

	if (!ReadFileBytes(dos, path, &length)) 
	{
		return 0;
	}
	if (file_bytes[0] == 0x89) 
	{
		return LoadPng(dos, path);
	}
	if (!FindAttribute(file_bytes, length, "href", href, sizeof(href)) &&
		!FindAttribute(file_bytes, length, "image", href, sizeof(href))) 
	{
		return 0;
	}
	if (href[0] == '/') 
	{
		CopyText(image, sizeof(image), href);
		return LoadPng(dos, image);
	}
	{
		size_t slash = 0;
		size_t path_length = 0;
		size_t out = 0;
		int nested = 0;
		while (href[out]) 
		{
			if (href[out] == '/') 
			{
				nested = 1;
			}
			out++;
		}
		if (!nested) 
		{
			while (path[path_length]) 
			{
				if (path[path_length] == '/') 
				{
					slash = path_length;
				}
				path_length++;
			}
			out = 0;
			if (slash) 
			{
				for (size_t index = 0; index <= slash && out + 1 < sizeof(image); index++) 
				{
					image[out++] = path[index];
				}
			}
			for (size_t index = 0; href[index] && out + 1 < sizeof(image); index++) 
			{
				image[out++] = href[index];
			}
			image[out] = '\0';
			{
				const uint32_t *beside = LoadPng(dos, image);
				if (beside) 
				{
					return beside;
				}
			}
		}
	}

	CopyText(image, sizeof(image), "/ENVARC/sys/");

	{
		size_t out = 0;

		while (image[out]) 
		{
			out++;
		}

		for (size_t index = 0; href[index] && out + 1 < sizeof(image); index++) 
		{
			image[out++] = href[index];
		}
		image[out] = '\0';
	}
	return LoadPng(dos, image);
}

static const char *FallbackName(const char *path, uint8_t kind)
{
	if (kind == MUI_ICON_DISK) 
	{
		return "def_disk";
	}
	if (kind == MUI_ICON_RAM) 
	{
		return "def_ram";
	}
	if (kind == MUI_ICON_TRASH) 
	{
		return "def_trash";
	}
	if (kind == MUI_ICON_DRAWER) 
	{
		return "def_drawer";
	}
	if (TextEnds(path, ".txt")) 
	{
		return "def_text";
	}
	if (TextEnds(path, ".png") || TextEnds(path, ".svg")) 
	{
		return "def_picture";
	}
	return "def_tool";
}

static const uint32_t *LoadDefault(DOSLibrary_t *dos, const char *name)
{
	char fallback[SASOS_FS_MAX_PATH + 1];
	size_t index = 0;

	CopyText(fallback, sizeof(fallback), "/ENVARC/sys/");
	while (fallback[index]) 
	{
		index++;
	}
	while (name[0] && index + 6 < sizeof(fallback)) 
	{
		fallback[index++] = *name++;
	}
	fallback[index++] = '.';
	fallback[index++] = 'i';
	fallback[index++] = 'n';
	fallback[index++] = 'f';
	fallback[index++] = 'o';
	fallback[index]   = '\0';

	return LoadInfo(dos, fallback);
}

static const char *DefaultNames(uint32_t index)
{
	static const char *names[] = 
	{
		"def_disk", 
		"def_drawer", 
		"def_tool", 
		"def_trash",
		"def_ram", 
		"def_text", 
		"def_picture"
	};
	return index < 7 ? names[index] : 0;
}

static const uint32_t *CachedDefault(const char *name)
{
	for (uint32_t index = 0; index < 7; index++) 
	{
		if (warm_image[index] && SameText(DefaultNames(index), name)) 
		{
			return warm_image[index];
		}
	}
	return 0;
}

void WorkbenchIconWarm(DOSLibrary_t *dos)
{
	if (!dos) 
	{
		return;
	}
	for (uint32_t index = 0; index < 7; index++) 
	{
		warm_image[index] = LoadDefault(dos, DefaultNames(index));
	}
}

const uint32_t *WorkbenchIconFor(DOSLibrary_t *dos, const char *path, uint8_t kind, int has_info)
{
	const uint32_t *image = 0;
	const char *name = FallbackName(path, kind);
	if (!dos) 
	{
		return 0;
	}

	(void)has_info;
	image = CachedDefault(name);

	if (image) 
	{
		return image;
	}
	return LoadDefault(dos, name);
}
