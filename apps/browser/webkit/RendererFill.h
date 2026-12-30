#pragma once
#include <stddef.h>
#include <stdint.h>

// The purecap newlib build clears one byte per iteration. Use aligned
// integer stores for the interior. Each store clears any overlapping
// capability tag, just like byte stores, without widening the destination.
static inline void *RendererFill(void *destination, int value, size_t count)
{
	typedef uint64_t Word __attribute__((__may_alias__));
	unsigned char *p = destination;
	unsigned char byte = (unsigned char)value;
	if (count >= 16) 
	{
		while ((size_t)(uintptr_t)p & (sizeof(Word) - 1)) 
		{
			*p++ = byte;
			--count;
		}
		Word pattern = byte * UINT64_C(0x0101010101010101);
		Word *words = (Word *)p;
		while (count >= 64) 
		{
			words[0] = words[1] = words[2] = words[3] = pattern;
			words[4] = words[5] = words[6] = words[7] = pattern;
			words += 8;
			count -= 64;
		}
		while (count >= sizeof(Word)) 
		{
			*words++ = pattern;
			count -= sizeof(Word);
		}
		p = (unsigned char *)words;
	}
	while (count--)
		*p++ = byte;
	return destination;
}
