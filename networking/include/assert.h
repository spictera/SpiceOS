#ifndef NET_ASSERT_H
#define NET_ASSERT_H
void NetPanic(const char *file,int line);
#define assert(condition) ((condition)?(void)0:NetPanic(__FILE__,__LINE__))
#endif
