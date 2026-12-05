/* Freestanding services used by QuickJS and HarfBuzz. No process/file APIs are
 * installed into JavaScript; wall time comes from the existing RTC device. */
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdarg.h>
#include <stdio.h>
#include <time.h>
#include <sys/time.h>
#include <fenv.h>
#include <errno.h>
#include "third_party/quickjs/dtoa.h"
#include <proto/exec.h>
#include <exec/execbase.h>
extern void uart_puts(const char *);
extern int lv_vsnprintf(char *,size_t,const char *,va_list);
static uint64_t TickNs(void){uint64_t ticks;__asm__ volatile("rdtime %0":"=r"(ticks));return ticks*100;}
static uint64_t wall_seconds,wall_tick;static int wall_ready;
static uint64_t WallMicroseconds(void)
{
 if(!wall_ready){
  IORequest_t request={0};uint64_t seconds=0;
  if(OpenDevice("platform.rtc",0,&request,0)==0){request.command=IO_CMD_READ;request.data=&seconds;request.length=sizeof(seconds);if(DoIO(&request)==0&&request.actual==sizeof(seconds))wall_seconds=seconds;CloseDevice(&request);}
  wall_tick=TickNs();wall_ready=1;
 }
 return wall_seconds*1000000+(TickNs()-wall_tick)/1000;
}
int gettimeofday(struct timeval *out,void *zone)
{(void)zone;if(!out)return -1;uint64_t now=WallMicroseconds();out->tv_sec=(time_t)(now/1000000);out->tv_usec=(long)(now%1000000);return 0;}
int clock_gettime(int clock,struct timespec *out)
{if(!out)return -1;uint64_t now=clock==CLOCK_MONOTONIC?TickNs():WallMicroseconds()*1000;out->tv_sec=(time_t)(now/1000000000);out->tv_nsec=(long)(now%1000000000);return 0;}
int getpid(void){return 1;}
long readlink(const char *path,char *buffer,size_t count){(void)path;(void)buffer;(void)count;errno=ENOSYS;return -1;}
int __secs_to_tm(long long,struct tm *);
long long __tm_to_secs(const struct tm *);
struct tm *gmtime_r(const time_t *seconds,struct tm *out)
{if(!seconds||!out||__secs_to_tm(*seconds,out)<0)return NULL;out->tm_gmtoff=0;out->tm_zone="UTC";return out;}
struct tm *localtime_r(const time_t *seconds,struct tm *out){return gmtime_r(seconds,out);}
time_t mktime(struct tm *value){return value?(time_t)__tm_to_secs(value):(time_t)-1;}
double difftime(time_t left,time_t right){return (double)left-(double)right;}
double strtod(const char *text,char **end)
{JSATODTempMem scratch;const char *next;double value=js_atod(text,&next,0,0,&scratch);if(end)*end=(char *)next;return value;}
float strtof(const char *text,char **end){return (float)strtod(text,end);}
long double strtold(const char *text,char **end){return (long double)strtod(text,end);}
double atof(const char *text){return strtod(text,NULL);}
int atoi(const char *text){return (int)strtol(text,NULL,10);}
long atol(const char *text){return strtol(text,NULL,10);}
long long atoll(const char *text){return (long long)strtol(text,NULL,10);}
long long strtoll(const char *text,char **end,int base){return strtol(text,end,base);}
unsigned long long strtoull(const char *text,char **end,int base){return strtoul(text,end,base);}
long labs(long value){return value<0?-value:value;}
long long llabs(long long value){return value<0?-value:value;}
char *getenv(const char *name){(void)name;return NULL;}
void exit(int status){(void)status;abort();}
void _Exit(int status){exit(status);}
extern void BrowserFTQsort(void *,size_t,size_t,int (*)(const void *,const void *));
void qsort(void *base,size_t count,size_t width,int (*compare)(const void *,const void *)){BrowserFTQsort(base,count,width,compare);}
int vsnprintf(char *out,size_t capacity,const char *format,va_list args){return lv_vsnprintf(out,capacity,format,args);}
int sprintf(char *out,const char *format,...){va_list args;va_start(args,format);int count=vsnprintf(out,(size_t)-1,format,args);va_end(args);return count;}
int vsprintf(char *out,const char *format,va_list args){return vsnprintf(out,(size_t)-1,format,args);}
char *strcat(char *out,const char *text){strcpy(out+strlen(out),text);return out;}
int fegetround(void){unsigned value;__asm__ volatile("frrm %0":"=r"(value));return value;}
int fesetround(int value){if(value<0||value>4)return -1;__asm__ volatile("fsrm %0"::"r"(value));return 0;}
int feclearexcept(int mask){unsigned flags;__asm__ volatile("frflags %0":"=r"(flags));flags&=~(unsigned)mask;__asm__ volatile("fsflags %0"::"r"(flags));return 0;}
int fetestexcept(int mask){unsigned flags;__asm__ volatile("frflags %0":"=r"(flags));return flags&(unsigned)mask;}
int feraiseexcept(int mask){unsigned flags;__asm__ volatile("frflags %0":"=r"(flags));flags|=(unsigned)mask;__asm__ volatile("fsflags %0"::"r"(flags));return 0;}

double fma(double a,double b,double c){return __builtin_fma(a,b,c);}
float fmaf(float a,float b,float c){return __builtin_fmaf(a,b,c);}
int printf(const char *format,...)
{char out[1024];va_list args;va_start(args,format);int n=vsnprintf(out,sizeof(out),format,args);va_end(args);uart_puts(out);return n;}
