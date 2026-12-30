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
	else if (count >= sizeof(uint64_t) && !(((size_t)(uintptr_t)d ^ (size_t)(uintptr_t)s) & (sizeof(uint64_t) - 1)))
	{
		typedef uint64_t Word64 __attribute__((__may_alias__));
		while ((size_t)(uintptr_t)d & (sizeof(uint64_t) - 1))
		{
			*d++ = *s++;
			--count;
		}
		Word64 *out = (Word64 *)d;
		const Word64 *in = (const Word64 *)s;
		while (count >= 4 * sizeof(Word64))
		{
			out[0] = in[0];
			out[1] = in[1];
			out[2] = in[2];
			out[3] = in[3];
			out += 4;
			in += 4;
			count -= 4 * sizeof(Word64);
		}
		while (count >= sizeof(Word64))
		{
			*out++ = *in++;
			count -= sizeof(Word64);
		}
		d = (unsigned char *)out;
		s = (const unsigned char *)in;
	}
	else if (count >= sizeof(uint32_t) && !(((size_t)(uintptr_t)d ^ (size_t)(uintptr_t)s) & (sizeof(uint32_t) - 1)))
	{
		typedef uint32_t Word32 __attribute__((__may_alias__));
		while ((size_t)(uintptr_t)d & (sizeof(uint32_t) - 1))
		{
			*d++ = *s++;
			--count;
		}
		Word32 *out = (Word32 *)d;
		const Word32 *in = (const Word32 *)s;
		while (count >= 4 * sizeof(Word32))
		{
			out[0] = in[0];
			out[1] = in[1];
			out[2] = in[2];
			out[3] = in[3];
			out += 4;
			in += 4;
			count -= 4 * sizeof(Word32);
		}
		while (count >= sizeof(Word32))
		{
			*out++ = *in++;
			count -= sizeof(Word32);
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
