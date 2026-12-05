#ifndef WB_FILE_PREVIEW_H
#define WB_FILE_PREVIEW_H

#include <stddef.h>
#include <stdint.h>

/* Keep valid UTF-8; replace binary controls and malformed sequences before
 * handing a bounded file preview to LVGL's text layout engine. */

static inline void WB_SanitizePreview(char *text,size_t length)
{
	for(size_t i = 0;i < length;)
	{
		unsigned c = (unsigned char)text[i];

		if(c < 128)
		{
			if((c < 32 && c != '\n' && c != '\t')||c == 127) text[i] = '.';
			i++;
			continue;
		}

		unsigned n = c >= 0xc2 && c <= 0xdf ? 2 : c >= 0xe0 && c <= 0xef ? 3 : c >= 0xf0 && c <= 0xf4 ? 4 : 0;
		uint32_t value = n ? c&((1u<<(7 - n)) - 1) : 0;
		int valid = n && n <= length - i;
		for(unsigned j = 1;valid && j < n;j++)
		{
			unsigned next = (unsigned char)text[i + j];

			if((next & 0xc0) != 0x80) valid = 0;

			value = (value<<6)|(next&63);
		}
		if(valid && (value<(n == 2 ? 0x80 : n == 3 ? 0x800 : 0x10000)||value > 0x10ffff||(value >= 0xd800 && value <= 0xdfff)))
			valid=0;
		if(valid) i += n;
		else text[i++] = '.';
	}
}

#endif
