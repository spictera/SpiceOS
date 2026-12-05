#include "net_platform.h"
#include <exec/execbase.h>
#include <proto/exec.h>
#include <string.h>

void *NetCalloc(size_t n, size_t bytes)
{
	if (bytes && n > SIZE_MAX / bytes) return NULL;
	size_t total=n*bytes;
	/* Bound parser/handshake memory requirements per allocation. */
	return total && total <= 256*1024 ? AllocVec(total,MEMF_CLEAR) : NULL;
}

void NetFree(void *p) 
{ 
	FreeVec(p); 
}

void *calloc(size_t n,size_t bytes) 
{ 
	return NetCalloc(n,bytes); 
}

void free(void *p) 
{ 
	NetFree(p); 
}

int NetSnprintf(char *out,size_t n,const char *fmt,...)
{
	va_list ap; 
	va_start(ap,fmt); 
	size_t count=0;

#define EMIT(c) do { if (n && count<n-1) out[count]=(c); count++; } while(0)

	while (*fmt) 
	{
		if (*fmt!='%') 
		{ 
			EMIT(*fmt++); 
			continue; 
		}

		fmt++; 
		if (*fmt=='%') 
		{ 
			EMIT(*fmt++); 
			continue; 
		}

		while (*fmt=='0' || (*fmt>='1' && *fmt<='9')) fmt++;

		int wide=0;

		if (*fmt=='z' || *fmt=='l') 
		{ 
			wide=1; 
			fmt++; 
			if (*fmt=='l') fmt++; 
		}

		if (*fmt=='s') 
		{ 
			const char *s=va_arg(ap,const char *); 
			if (!s) s="(null)"; 
			while (*s) 
			{ 
				EMIT(*s); 
				s++; 
			} 
		}
		else 
		if (*fmt=='c') 
		{ 
			EMIT((char)va_arg(ap,int)); 
		}
		else 
		{
			unsigned base=(*fmt=='x' || *fmt=='X')?16:10;
			uint64_t v;
			if (*fmt=='d' || *fmt=='i') 
			{
				int64_t signed_v=wide?va_arg(ap,long):va_arg(ap,int);
				if (signed_v<0) 
				{ 
					EMIT('-'); 
					v=-(uint64_t)signed_v; 
				} 
				else v=signed_v;
			}
			else v=wide?va_arg(ap,unsigned long):va_arg(ap,unsigned int);
			char digits[32]; 
			size_t k=0; 

			do 
			{ 
				digits[k++]="0123456789abcdef"[v%base]; v/=base; 
			} while(v);

			while(k) 
			{ 
				EMIT(digits[k-1]); 
				k--; 
			}
		}
		if (*fmt) fmt++;
	}

	if (n) out[count<n?count:n-1]=0;

	va_end(ap); 
	return (int)count;
#undef EMIT
}

extern void uart_puts(const char *);
void NetPanic(const char *file,int line)
{ 
	char out[160];
	NetSnprintf(out,sizeof(out),"networking.service assertion: %s:%d\r\n",file,line);
	uart_puts(out);
	for(;;)__asm__ volatile("wfi"); 
}
