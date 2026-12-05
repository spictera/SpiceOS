#ifndef WB_ICON_LAYOUT_H
#define WB_ICON_LAYOUT_H

#include <stdint.h>
#include <stddef.h>
#include <string.h>
#define WB_LAYOUT_NAME ".wb-icons"

typedef struct WB_IconPosition 
{
	char name[64];
	int32_t x,y;
} WB_IconPosition;

typedef struct WB_LayoutHeader 
{
	char magic[8];
	uint32_t version,count,checksum,reserved;
} WB_LayoutHeader;

_Static_assert(sizeof(WB_IconPosition) == 72,"layout record ABI");
_Static_assert(sizeof(WB_LayoutHeader) == 24,"layout header ABI");
static inline uint32_t WB_LayoutChecksum(const void *data,size_t n)
{
	const uint8_t *p = data;
	uint32_t h = 2166136261u;

	for(size_t i = 0;i < n;i++)
		h = (h^((i >= 16 && i < 20) ? 0 : p[i])) * 16777619u;

		return h;
}

static inline int WB_PositionValid(const WB_IconPosition *p)
{
	size_t n = 0;
	while(n < 64 && p->name[n])
	{
		if(p->name[n] == '/') return 0;
		n++;
	}

	return n && n < 64 && p->x >= 0 && p->y >= 0 && p->x < INT32_MAX - 100 && p->y < INT32_MAX - 82;
}

static inline int WB_LayoutValid(const void *data,size_t n)
{
	if(n < 24) return 0;

	const WB_LayoutHeader *h = data;

	if(memcmp(h->magic,"WBICON1",8)||h->version != 1||h->count > (n - 24) / 72||n != 24 + (size_t)h->count * 72||h->checksum != WB_LayoutChecksum(data,n))
		return 0;

	const WB_IconPosition *positions = (const WB_IconPosition *)(h + 1);
	for(uint32_t i = 0;i < h->count;i++)
		if(!WB_PositionValid(&positions[i]))
			return 0;

	return 1;
}

#endif
