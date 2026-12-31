/* Built as a separate resident image and exercised through program.library. */
#define _GNU_SOURCE
#include <spiceos/exec_startup.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include <stdint.h>
static int constructed,finished;
static FILE *report;
static void Construct(void) __attribute__((constructor));
static void Destruct(void) __attribute__((destructor));
static void Construct(void){constructed=1;}
#ifdef SPICEOS_NEWLIB_CXX_TEST
static unsigned cxx_finalized;
void NewlibCxxStaticDone(unsigned id)
{
    if(!finished||id!=2-cxx_finalized)fputs("newlib check failed: C++ finalizer order\n",stderr);
    cxx_finalized++;
}
#endif
static void Destruct(void){
#ifdef SPICEOS_NEWLIB_CXX_TEST
    if(cxx_finalized!=2)fputs("newlib check failed: C++ finalizer count\n",stderr);
    else puts("newlib C++ global and local static destructors passed");
#endif
    if(constructed&&finished)fputs("destructor\n",report);
}
static void AtExit(void){fputs("atexit\n",report);finished=1;}
#define CHECK(c) do {if(!(c)){fprintf(stderr,"newlib check failed: application %s\n",#c);return 90;}}while(0)
#ifdef SPICEOS_NEWLIB_BROTLI_TEST
extern int NewlibBrotliSelfTest(void);
#endif
#ifdef SPICEOS_NEWLIB_CXX_TEST
extern int NewlibCxxSelfTest(void);
#endif
#ifdef SPICEOS_NEWLIB_THREADS_TEST
extern int NewlibThreadsSelfTest(void);
#endif
#ifdef SPICEOS_WEBCORE_TEST
#include "apps/browser/webkit/session.h"
#include <exec/execbase.h>
#include <proto/exec.h>
extern int NewlibWebCoreSelfTest(WebCoreSession *);
static WebCoreLibrary webCoreLibrary = {
    .library = { .name = WEBCORE_SESSION_NAME, .version = WEBCORE_KEYBOARD_VERSION },
};
#endif
#ifdef SPICEOS_NEWLIB_WTF_TEST
extern int NewlibWtfSelfTest(void);
#endif
#ifdef SPICEOS_NEWLIB_JSC_TEST
extern int NewlibJavaScriptCoreSelfTest(void);
#endif
#ifdef SPICEOS_NEWLIB_BROWSER_TEST
extern int NewlibBrowserSelfTest(void);
#endif
static int Main(int argc,char **argv)
{
    CHECK(constructed&&argc==2&&!strcmp(argv[1],"acceptance"));
    CHECK(!errno);
    void **allocation=calloc(2,sizeof(void *));CHECK(allocation&&!allocation[0]&&!allocation[1]);
    allocation[0]=argv[1];
    allocation=realloc(allocation,512);CHECK(allocation);
    CHECK(__builtin_cheri_equal_exact(allocation[0],argv[1]));
    volatile size_t impossible=SIZE_MAX;
    CHECK(!realloc(allocation,impossible)&&errno==ENOMEM);
    CHECK(__builtin_cheri_equal_exact(allocation[0],argv[1]));
    char out[160];
    CHECK(snprintf(out,sizeof(out),"pointer:%p:%d",(void *)allocation,19)>0);
    char *separator=strrchr(out,':');CHECK(separator&&!strcmp(separator+1,"19"));
    free(allocation);
    CHECK(snprintf(out,sizeof(out),"%s:%d:%lu:%zu:%.2f","format",-17,123456789UL,(size_t)48,1.25)==28);
    if(strcmp(out,"format:-17:123456789:48:1.25"))fprintf(stderr,"newlib format observed: [%s]\n",out);
    CHECK(!strcmp(out,"format:-17:123456789:48:1.25"));
    int number=0;double fraction=0;char word[16];
    CHECK(sscanf("input -41 2.5","%15s %d %lf",word,&number,&fraction)==3);
    CHECK(!strcmp(word,"input")&&number==-41&&fraction==2.5);
    CHECK(snprintf(out,5,"abcdef")==6&&!strcmp(out,"abcd"));
    errno=0;CHECK(open("/missing-newlib-file",O_RDONLY)==-1&&errno==ENOENT);
    CHECK(open("/runtime.txt",O_RDONLY|O_TRUNC)==-1&&errno==EINVAL);
    int fd=open("/runtime.txt",O_RDWR|O_CREAT|O_EXCL,0600);CHECK(fd>=3);
    CHECK(open("/runtime.txt",O_WRONLY|O_CREAT|O_EXCL,0600)==-1&&errno==EEXIST);
    CHECK(write(fd,"abc",3)==3&&lseek(fd,0,SEEK_SET)==0);
    memset(out,0,sizeof(out));CHECK(read(fd,out,3)==3&&!memcmp(out,"abc",3));
    struct stat st;CHECK(fstat(fd,&st)==0&&S_ISREG(st.st_mode)&&st.st_size==3);
    CHECK(stat("/runtime.txt",&st)==0&&S_ISREG(st.st_mode)&&st.st_size==3);
    CHECK(stat("/",&st)==0&&S_ISDIR(st.st_mode));
    CHECK(stat("/missing-newlib-file",&st)==-1&&errno==ENOENT);
    CHECK(!isatty(fd)&&errno==ENOTTY);
    CHECK(lseek(fd,-1,SEEK_SET)==-1&&errno==EINVAL);
    int alias=dup(fd);CHECK(alias>=3&&alias!=fd);
    CHECK(lseek(alias,1,SEEK_SET)==1&&read(fd,out,1)==1&&out[0]=='b');
    CHECK(close(fd)==0&&close(fd)==-1&&errno==EBADF);
    CHECK(read(alias,out,1)==1&&out[0]=='c'&&close(alias)==0);
    CHECK(dup(alias)==-1&&errno==EBADF);
    alias=dup(STDOUT_FILENO);
    CHECK(alias>=3&&isatty(alias)&&fstat(alias,&st)==0&&S_ISCHR(st.st_mode));
    CHECK(close(alias)==0&&isatty(STDOUT_FILENO));
    fd=open("/runtime-resize.txt",O_RDWR|O_CREAT|O_EXCL,0600);CHECK(fd>=3);
    CHECK(write(fd,"abc",3)==3&&ftruncate(fd,1)==0);
    CHECK(lseek(fd,0,SEEK_CUR)==3&&fstat(fd,&st)==0&&st.st_size==1);
    CHECK(ftruncate(fd,520)==0&&fsync(fd)==0&&lseek(fd,0,SEEK_CUR)==3);
    CHECK(lseek(fd,0,SEEK_SET)==0&&read(fd,out,4)==4&&!memcmp(out,"a\0\0\0",4));
    CHECK(lseek(fd,-1,SEEK_END)==519&&read(fd,out,1)==1&&out[0]=='\0');
    CHECK(ftruncate(fd,0)==0&&fstat(fd,&st)==0&&st.st_size==0&&close(fd)==0);
    fd=open("/runtime-resize.txt",O_RDONLY);CHECK(fd>=3);
    CHECK(ftruncate(fd,1)==-1&&errno==EINVAL);
    CHECK(fsync(fd)==0&&close(fd)==0&&unlink("/runtime-resize.txt")==0);
    CHECK(fsync(fd)==-1&&errno==EBADF);
    CHECK(mkdir("/runtime-dir",0700)==0);
    CHECK(access("/runtime-dir",R_OK|W_OK|X_OK)==0);
    CHECK(mkdir("/runtime-dir",0700)==-1&&errno==EEXIST);
    CHECK(chdir("/runtime-dir")==0);
    CHECK(getcwd(out,sizeof(out))==out&&!strcmp(out,"/runtime-dir"));
    CHECK(getcwd(out,1)==NULL&&errno==ERANGE);
    char *cwd=getcwd(NULL,0);CHECK(cwd&&!strcmp(cwd,"/runtime-dir"));free(cwd);
    fd=open("child",O_WRONLY|O_CREAT|O_EXCL,0600);CHECK(fd>=3&&close(fd)==0);
    CHECK(opendir("child")==NULL&&errno==ENOTDIR);
    CHECK(opendir("missing")==NULL&&errno==ENOENT);
    DIR *directory=opendir(".");
    CHECK(directory);
    struct dirent *entry=readdir(directory);
    CHECK(entry&&entry->d_type==DT_REG&&!strcmp(entry->d_name,"child"));
    errno=0;
    CHECK(readdir(directory)==NULL&&errno==0);
    CHECK(closedir(directory)==0);
    puts("newlib directory stream enumerated a SpiceFS file");
    CHECK(chdir("child")==-1&&errno==ENOTDIR);
    CHECK(rmdir("child")==-1&&errno==ENOTDIR);
    CHECK(rmdir("/runtime-dir")==-1&&errno==ENOTEMPTY);
    CHECK(unlink("child")==0&&chdir("/")==0&&rmdir("/runtime-dir")==0);
    CHECK(access("/runtime-dir",F_OK)==-1&&errno==ENOENT);
    CHECK(access("/",8)==-1&&errno==EINVAL);
    CHECK(getcwd(out,sizeof(out))==out&&!strcmp(out,"/"));
    fd=open("/runtime.txt",O_RDONLY);CHECK(fd>=3);
    CHECK((fcntl(fd,F_GETFL)&O_ACCMODE)==O_RDONLY);
    CHECK(write(fd,"x",1)==-1&&errno==EBADF);
    CHECK(read(fd,NULL,1)==-1&&errno==EFAULT);
    FILE *wrapped=fdopen(fd,"r");CHECK(wrapped&&fclose(wrapped)==0);
    CHECK(close(fd)==-1&&errno==EBADF);
    fd=open("/runtime.txt",O_WRONLY|O_APPEND);CHECK(fd>=3);
    CHECK(read(fd,out,1)==-1&&errno==EBADF);
    CHECK(lseek(fd,0,SEEK_SET)==0&&write(fd,"d",1)==1&&close(fd)==0);
    FILE *stream=fopen("/runtime.txt","r+");CHECK(stream);
    CHECK(fread(out,1,4,stream)==4&&!memcmp(out,"abcd",4));
    CHECK(fseek(stream,1,SEEK_SET)==0&&fputc('X',stream)=='X'&&fflush(stream)==0);
    CHECK(fseek(stream,0,SEEK_SET)==0&&fread(out,1,4,stream)==4&&!memcmp(out,"aXcd",4));
    CHECK(fgetc(stream)==EOF&&feof(stream)&&!ferror(stream));
    clearerr(stream);CHECK(!feof(stream)&&fclose(stream)==0);
    stream=fopen("/runtime.txt","w");CHECK(stream&&fputs("reset",stream)>=0&&fclose(stream)==0);
    stream=fopen("/runtime.txt","a+");CHECK(stream);
    CHECK(fseek(stream,0,SEEK_SET)==0&&fputs("!",stream)>=0&&fflush(stream)==0);
    CHECK(fseek(stream,0,SEEK_SET)==0&&fread(out,1,6,stream)==6&&!memcmp(out,"reset!",6));
    CHECK(fclose(stream)==0);
    int descriptors[8],count=0;
    while(count<8){int value=open("/runtime.txt",O_RDONLY);CHECK(value>=3);descriptors[count++]=value;}
    CHECK(open("/runtime.txt",O_RDONLY)==-1&&errno==EMFILE);
    CHECK(dup(descriptors[0])==-1&&errno==EMFILE);
    for(int i=0;i<count;i++)CHECK(close(descriptors[i])==0);
    CHECK(unlink("/runtime.txt")==0);
    struct timespec a,b,res;
    CHECK(clock_gettime(CLOCK_MONOTONIC,&a)==0);
    do {CHECK(clock_gettime(CLOCK_MONOTONIC,&b)==0);}while(a.tv_sec==b.tv_sec&&a.tv_nsec==b.tv_nsec);
    CHECK(b.tv_sec>a.tv_sec||(b.tv_sec==a.tv_sec&&b.tv_nsec>a.tv_nsec));
    CHECK(clock_getres(CLOCK_MONOTONIC,&res)==0&&res.tv_sec==0&&res.tv_nsec==100);
    CHECK(clock_gettime(CLOCK_REALTIME,&a)==0&&a.tv_sec>1700000000&&a.tv_nsec>=0&&a.tv_nsec<1000000000L);
    struct timeval tv;CHECK(gettimeofday(&tv,NULL)==0&&tv.tv_sec>=a.tv_sec&&tv.tv_usec>=0&&tv.tv_usec<1000000);
    CHECK(time(NULL)>=a.tv_sec);
    CHECK(clock_gettime((clockid_t)-99,&a)==-1&&errno==EINVAL);
    CHECK(clock_gettime(CLOCK_MONOTONIC,NULL)==-1&&errno==EFAULT);
    CHECK(clock()==(clock_t)-1&&errno==ENOTSUP);
    CHECK(clock_getres(CLOCK_THREAD_CPUTIME_ID,&res)==0&&res.tv_sec==0&&res.tv_nsec==100);
    CHECK(clock_gettime(CLOCK_THREAD_CPUTIME_ID,&a)==0);
    do {CHECK(clock_gettime(CLOCK_THREAD_CPUTIME_ID,&b)==0);}while(a.tv_sec==b.tv_sec&&a.tv_nsec==b.tv_nsec);
    CHECK(b.tv_sec>a.tv_sec||(b.tv_sec==a.tv_sec&&b.tv_nsec>a.tv_nsec));
    struct timespec sleep = {.tv_nsec=200000000};
    CHECK(nanosleep(&sleep,NULL)==0);
    CHECK(clock_gettime(CLOCK_THREAD_CPUTIME_ID,&a)==0);
    int64_t dispatched = (a.tv_sec-b.tv_sec)*INT64_C(1000000000)+a.tv_nsec-b.tv_nsec;
    CHECK(dispatched>=0&&dispatched<sleep.tv_nsec);
    puts("newlib current task CPU clock advances while scheduled and excludes sleep");
#ifdef SPICEOS_NEWLIB_BROTLI_TEST
    CHECK(NewlibBrotliSelfTest());
#endif
#ifdef SPICEOS_LADYBIRD_TOKEN_TEST
    extern int LadybirdTokenTest(void);
    CHECK(LadybirdTokenTest());
#endif
#ifdef SPICEOS_LADYBIRD_TEST
    extern int LadybirdBenchmark(void);
    CHECK(LadybirdBenchmark());
#endif
#ifdef SPICEOS_NEWLIB_CXX_TEST
    CHECK(NewlibCxxSelfTest());
#endif
#ifdef SPICEOS_WEBCORE_TEST
    if (!strcmp(argv[0], "Return")) {
        /* Only the resident instance needs the live surface. Keep it out of
           the 128 MiB program image and retain it with the published library. */
        webCoreLibrary.session = calloc(1, sizeof(WebCoreSession));
        CHECK(webCoreLibrary.session);
        AddLibrary(&webCoreLibrary);
        CHECK(NewlibWebCoreSelfTest(webCoreLibrary.session));
    } else
        CHECK(NewlibWebCoreSelfTest(NULL));
#endif
#ifdef SPICEOS_NEWLIB_WTF_TEST
    CHECK(NewlibWtfSelfTest());
#endif
#ifdef SPICEOS_NEWLIB_THREADS_TEST
    CHECK(NewlibThreadsSelfTest());
#endif
#ifdef SPICEOS_NEWLIB_JSC_TEST
    CHECK(NewlibJavaScriptCoreSelfTest());
#endif
#ifdef SPICEOS_NEWLIB_BROWSER_TEST
    CHECK(NewlibBrowserSelfTest());
    puts("browser self test passed");
#endif
    report=fopen("/runtime-report.txt","w");CHECK(report);
    CHECK(fputs("main\n",report)>=0&&atexit(AtExit)==0);
    /* Intentionally leave one FILE and one descriptor for startup cleanup. */
    CHECK(open("/runtime-report.txt",O_RDONLY)>=3);
    puts("newlib loaded application stdio, DOS descriptors and clocks passed");
    if(!strcmp(argv[0],"Return"))return 23;
    exit(23);
}
int app_main(int argc,char **argv){return SpiceOSNewlibRunMain(argc,argv,Main);}
