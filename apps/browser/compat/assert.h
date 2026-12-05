#ifdef __cplusplus
extern "C" {
#endif
#ifndef BROWSER_ASSERT_H
#define BROWSER_ASSERT_H
void browser_assert(const char *,const char *,unsigned) __attribute__((noreturn));
#define assert(x) ((x)?(void)0:browser_assert(#x,__FILE__,__LINE__))
#endif

#ifdef __cplusplus
}
#endif
