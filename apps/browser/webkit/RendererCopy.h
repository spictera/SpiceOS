#pragma once
#include <stddef.h>
#include <stdint.h>

// Whole aligned capabilities must retain their tags. When alignments
// differ no whole capability can land on a capability boundary.
static inline void *RendererCopy(void *destination, const void *source, size_t count)
{
	typedef uintptr_t Word __attribute__((__may_alias__));
	unsigned char *d = destination;
	const unsigned char *s = source;
	const size_t mask = sizeof(Word) - 1;
	if (count >= sizeof(Word) && !(((size_t)(uintptr_t)d ^ (size_t)(uintptr_t)s) & mask)) 
	{
		while ((size_t)(uintptr_t)d & mask) 
		{
			*d++ = *s++;
			--count;
		}
		Word *out = (Word *)d;
		const Word *in = (const Word *)s;
		while (count >= 4 * sizeof(Word)) 
		{
			out[0] = in[0];
			out[1] = in[1];
			out[2] = in[2];
			out[3] = in[3];
			out += 4;
			in += 4;
			count -= 4 * sizeof(Word);
		}
		while (count >= sizeof(Word)) 
		{
			*out++ = *in++;
			count -= sizeof(Word);
		}
		d = (unsigned char *)out;
		s = (const unsigned char *)in;
	}
	while (count >= 8) 
	{
		d[0] = s[0];
		d[1] = s[1];
		d[2] = s[2];
		d[3] = s[3];
		d[4] = s[4];
		d[5] = s[5];
		d[6] = s[6];
		d[7] = s[7];
		d += 8;
		s += 8;
		count -= 8;
	}
	while (count--)
		*d++ = *s++;
	return destination;
}
