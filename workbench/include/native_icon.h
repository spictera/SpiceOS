#ifndef WB_NATIVE_ICON_H
#define WB_NATIVE_ICON_H

#include <stdint.h>
#include <stddef.h>

/* Decode the bounded classic 32x32, 1/2-plane subset used by SPICEOS defaults.
 * No serialized pointers are ever dereferenced. Unsupported icons fall back. */

static inline unsigned WB_Icon16(const uint8_t *p)
{
	return (unsigned) p[0]<<8|p[1];
}

static inline unsigned WB_Icon32(const uint8_t *p)
{
	return WB_Icon16(p)<<16|WB_Icon16(p + 2);
}

static inline int WB_DecodeNativeIcon(const uint8_t *p,size_t n,uint32_t out[1024])
{
	if(n<98||WB_Icon16(p) != 0xe310||WB_Icon16(p + 2) != 1||!WB_Icon32(p + 22)||WB_Icon32(p + 66))
		return 0;
	const uint8_t *h = p + 78;
	unsigned w = WB_Icon16(h+4),height = WB_Icon16(h+6),depth = WB_Icon16(h+8);

	if(w != 32||height != 32||!depth||depth > 2||h[14] != (1u<<depth) - 1||h[15]||WB_Icon32(h + 16))
		return 0;
	if(n < 98 + depth * 128)
		return 0;

	static const uint32_t palette[] = {0,0xff000000,0xffffffff,0xff0055aa};
	for(unsigned y = 0;y < 32;y++)
		for(unsigned x = 0;x < 32;x++)
		{
			unsigned color = 0;
			for(unsigned b = 0;b < depth;b++)
				color|=((p[98 + b * 128 + y * 4 + x / 8]>>(7 - x%8))&1)<<b;
			out[y * 32 + x] = palette[color];
		}
	return 1;
}
#endif
