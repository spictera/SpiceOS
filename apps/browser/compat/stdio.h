#ifdef __cplusplus
extern "C" {
#endif
#ifndef BROWSER_STDIO_H
#define BROWSER_STDIO_H
#include <stddef.h>
typedef struct BrowserFile FILE;
extern FILE *stderr;
typedef long fpos_t;
#ifndef EOF
#define EOF (-1)
#endif
extern FILE *stdin,*stdout;
int remove(const char *);int rename(const char *,const char *);FILE *tmpfile(void);char *tmpnam(char *);
int fclose(FILE *);int fflush(FILE *);FILE *fopen(const char *,const char *);FILE *freopen(const char *,const char *,FILE *);
void setbuf(FILE *,char *);int setvbuf(FILE *,char *,int,size_t);
int fgetc(FILE *);char *fgets(char *,int,FILE *);int fputc(int,FILE *);int fputs(const char *,FILE *);
int getc(FILE *);int getchar(void);int putc(int,FILE *);int putchar(int);int puts(const char *);int ungetc(int,FILE *);
size_t fread(void *,size_t,size_t,FILE *);size_t fwrite(const void *,size_t,size_t,FILE *);
int fgetpos(FILE *,fpos_t *);int fsetpos(FILE *,const fpos_t *);int fseek(FILE *,long,int);long ftell(FILE *);void rewind(FILE *);
void clearerr(FILE *);int feof(FILE *);int ferror(FILE *);void perror(const char *);
#include <stdarg.h>
int sprintf(char *,const char *,...);int sscanf(const char *,const char *,...);int scanf(const char *,...);int fscanf(FILE *,const char *,...);
int vprintf(const char *,va_list);int vfprintf(FILE *,const char *,va_list);int vsprintf(char *,const char *,va_list);int vsnprintf(char *,size_t,const char *,va_list);
int vsscanf(const char *,const char *,va_list);int vscanf(const char *,va_list);int vfscanf(FILE *,const char *,va_list);
int printf(const char *,...);
int fprintf(FILE *,const char *,...);
int snprintf(char *,size_t,const char *,...);
#endif

#ifdef __cplusplus
}
#endif
