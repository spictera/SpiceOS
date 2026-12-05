#include "../string.h"
#include <stdint.h>

/* Preserve CHERI tags in aligned pointer-bearing object copies.
 * may_alias also permits copying aligned non-pointer object representations. */

typedef void *CopyPointer __attribute__((may_alias));
typedef uint32_t CopyWord __attribute__((may_alias));

void *memcpy(void *dst, const void *src, size_t n)
{
	unsigned char *d = dst;
	const unsigned char *s = src;
	while (n && ((uintptr_t)d & 15))
	{
		*d++ = *s++;
		n--;
	}

	if (((uintptr_t)s & 15) == 0)
	{
		while (n >= sizeof(void *))
		{
			*(CopyPointer *)d = *(const CopyPointer *)s;
			d += sizeof(void *);
			s += sizeof(void *);
			n -= sizeof(void *);
		}
	}

	/* With different capability-granule alignment no source tag can land
	 * on an aligned destination slot. Numeric words preserve those required
	 * cleared tags, and avoid byte-at-a-time copies of shifted pixel rows. */

	if (((uintptr_t)d & 3) == 0 && ((uintptr_t)s & 3) == 0)
	{
		while (n >= 16)
		{
			((CopyWord *)d)[0] = ((const CopyWord *)s)[0];
			((CopyWord *)d)[1] = ((const CopyWord *)s)[1];
			((CopyWord *)d)[2] = ((const CopyWord *)s)[2];
			((CopyWord *)d)[3] = ((const CopyWord *)s)[3];
			d += 16;
			s += 16;
			n -= 16;
		}
		while (n >= 4)
		{
			*(CopyWord *)d = *(const CopyWord *)s;
			d += 4;
			s += 4;
			n -= 4;
		}
	}
	while (n--) *d++ = *s++;
	return dst;
}

void *memmove(void *dst, const void *src, size_t n)
{
	if ((uintptr_t)dst <= (uintptr_t)src) return memcpy(dst, src, n);

	unsigned char *d = (unsigned char *)dst + n;
	const unsigned char *s = (const unsigned char *)src + n;

	while (n && ((uintptr_t)d & 15)) 
	{ 
		*--d = *--s; 
		n--; 
	}

	if (((uintptr_t)s & 15) == 0) 
	{
		while (n >= sizeof(void *)) 
		{
			d -= sizeof(void *); 
			s -= sizeof(void *);
			*(CopyPointer *)d = *(const CopyPointer *)s; 
			n -= sizeof(void *);
		}
	}
	if (((uintptr_t)d & 3) == 0 && ((uintptr_t)s & 3) == 0) 
	{
		while (n >= 4) 
		{
			d -= 4; 
			s -= 4;
			*(CopyWord *)d = *(const CopyWord *)s; 
			n -= 4;
		}
	}
	while (n--) *--d = *--s;
	return dst;
}

int memcmp(const void *left, const void *right, size_t length)
{
	const unsigned char *left_bytes = left;
	const unsigned char *right_bytes = right;
	for (size_t index = 0; index < length; index++)
	{
		if (left_bytes[index] != right_bytes[index])
		{
			return left_bytes[index] - right_bytes[index];
		}
	}
	return 0;
}

int strcmp(const char *left, const char *right)
{
	while (*left && *left == *right)
	{
		left++;
		right++;
	}
	return (unsigned char)*left - (unsigned char)*right;
}

int strncmp(const char *left, const char *right, size_t length)
{
	for (size_t index = 0; index < length; index++) 
	{
		unsigned char left_byte = (unsigned char)left[index];
		unsigned char right_byte = (unsigned char)right[index];
		if (left_byte != right_byte || !left_byte) 
		{
			return left_byte - right_byte;
		}
	}
	return 0;
}

size_t strlen(const char *text)
{
	const char *end = text;
	while (*end) 
	{
		end++;
	}
	return (size_t)(end - text);
}

void *memset(void *p, int value, size_t n)
{ 
		volatile unsigned char *d = p; 
		while(n--) *d++ = (unsigned char)value; 
		return p; 
}

void *memchr(const void *p,int c,size_t n)
{
	const unsigned char *s = p;
	while(n--)
	{
		if(*s == (unsigned char)c) return (void *)s;
		s++;
	}
	return NULL;
}

char *strcpy(char *d,const char *s)
{
	char *r = d;
	while((*d++ = *s++)) {}

	return r;
}

char *strncpy(char *d,const char *s,size_t n)
{
	char *r = d;
	while(n && *s)
	{
		*d++ = *s++;
		n--;
	}
	while(n--) *d++ = 0;

	return r;
}

char *strchr(const char *s,int c)
{
	do
	{
		if(*s == (char)c) return (char *)s;
	} while(*s++);

	return NULL;
}

char *strrchr(const char *s,int c)
{
	const char *r = NULL;
	do
	{
		if(*s == (char)c)r = s;
	} while(*s++);

	return (char *)r;
}

char *strstr(const char *s,const char *needle)
{
	size_t n = strlen(needle);
	if(!n) return (char *)s;

	for(;*s;s++) 
		if(!strncmp(s,needle,n))
			return (char *)s;

	return NULL;
}

int strncasecmp(const char *a,const char *b,size_t n)
{
	while(n--)
	{
		unsigned x = (unsigned char)*a++,y = (unsigned char)*b++;

		if(x >= 'A' && x <= 'Z')x += 32;
		if(y >= 'A' && y <= 'Z')y += 32;
		if(x!=y) return x < y ? -1 : 1;
		if(!x) break;
	}

	return 0;
}

int strcasecmp(const char *a,const char *b)
{
	return strncasecmp(a,b,SIZE_MAX);
}
