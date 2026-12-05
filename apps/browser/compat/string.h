#ifdef __cplusplus
extern "C" {
#endif
#include "../../../string.h"
char *strdup(const char *);

char *strcat(char *,const char *);char *strncat(char *,const char *,size_t);
char *strrchr(const char *,int);char *strpbrk(const char *,const char *);
size_t strspn(const char *,const char *);size_t strcspn(const char *,const char *);
char *strtok(char *,const char *);char *strerror(int);int strcoll(const char *,const char *);size_t strxfrm(char *,const char *,size_t);
#ifdef __cplusplus
}
#endif
