#ifdef __cplusplus
extern "C" {
#endif
#ifndef BROWSER_STDLIB_H
#define BROWSER_STDLIB_H
#include <stddef.h>
#ifndef alloca
#define alloca(n) __builtin_alloca(n)
#endif
void *malloc(size_t);
void *calloc(size_t,size_t);
void *realloc(void *,size_t);
void free(void *);
void abort(void) __attribute__((noreturn));
void *bsearch(const void *,const void *,size_t,size_t,int (*)(const void *,const void *));
long strtol(const char *,char **,int);
unsigned long strtoul(const char *,char **,int);
double atof(const char *);
int atoi(const char *);
long atol(const char *);
long long atoll(const char *);
long long llabs(long long);
long labs(long);
long long strtoll(const char *,char **,int);
unsigned long long strtoull(const char *,char **,int);
double strtod(const char *,char **);
float strtof(const char *,char **);
long double strtold(const char *,char **);
typedef struct {int quot,rem;} div_t;
typedef struct {long quot,rem;} ldiv_t;
typedef struct {long long quot,rem;} lldiv_t;
div_t div(int,int);ldiv_t ldiv(long,long);lldiv_t lldiv(long long,long long);
int atexit(void (*)(void));void exit(int) __attribute__((noreturn));void _Exit(int) __attribute__((noreturn));
int rand(void);void srand(unsigned);
char *getenv(const char *);
void *aligned_alloc(size_t,size_t);
void qsort(void *,size_t,size_t,int (*)(const void *,const void *));
int system(const char *);
int mblen(const char *,size_t);int mbtowc(int *,const char *,size_t);int wctomb(char *,int);
size_t mbstowcs(int *,const char *,size_t);size_t wcstombs(char *,const int *,size_t);
#endif
int abs(int);

#ifdef __cplusplus
}
#endif
