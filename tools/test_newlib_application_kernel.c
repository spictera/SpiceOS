#include <exec/execbase.h>
#include <proto/exec.h>
#include "libraries/program_library.h"
#include "libraries/dos_library.h"
#include "services/service.h"
#include "filesystem/spice_fs.h"
#include "kernel_services.h"
#include <string.h>
extern void uart_puts(const char *);
#define CHECK(c) do{if(!(c)){uart_puts("newlib check failed: loaded startup " #c "\r\n");return;}}while(0)
static void Run(void)
{
    uint64_t start,now;__asm__ volatile("rdtime %0":"=r"(start));
    while(!FindService(SPICE_FS_SERVICE_NAME)){
        __asm__ volatile("rdtime %0":"=r"(now));CHECK(now-start<500000000);
    }
    ProgramLibrary_t *program=OpenLibrary(PROGRAM_LIBRARY_NAME,1);CHECK(program);
    DOSLibrary_t *dos=OpenLibrary(DOS_LIBRARY_NAME,DOS_FLAGS_LIBRARY_VERSION);CHECK(dos);
    const char *paths[]={"/NewlibTest","/NewlibReturn"};
    for(unsigned i=0;i<2;i++){
        int error;int (*entry)(int,char **)=(int (*)(int,char **))program->Load(paths[i],&error);
        CHECK(entry&&error==0);
        char *argv[]={i?"Return":"Exit","acceptance",NULL};
        int status = entry(2,argv);
        if(status!=23){
            char hex[]="0x00000000\r\n";
            for(unsigned j=0;j<8;j++)hex[9-j]="0123456789abcdef"[((unsigned)status>>(4*j))&15];
            uart_puts("newlib application exit status: ");
            uart_puts(hex);
        }
        CHECK(status==23);
        CHECK(entry(2,argv)==-1);
        DOSFile_t *file=dos->OpenFile("/runtime-report.txt",DOS_MODE_READ);CHECK(file);
        char buffer[64]={0};
        CHECK(dos->ReadFile(file,buffer,sizeof(buffer))==23);
        CHECK(!strcmp(buffer,"main\natexit\ndestructor\n"));
        CHECK(dos->CloseFile(file)==0&&dos->DeleteFile("/runtime-report.txt")==0);
    }
    CloseLibrary(&dos->library);CloseLibrary(&program->library);
    uart_puts("newlib loaded startup, constructors, exit callbacks and stream cleanup passed\r\n");
}
int NewlibApplicationSelfTest(void)
{
    static Task_t task={.tc_Name="newlib.application.test"};
    /* JavaScriptCore reserves 128 KiB below its soft native stack limit. */
    static _Alignas(16) unsigned char stack[256 * 1024];
    return ExecSetTaskCredentials(&task,1001,100,1004)&&AddTask(&task,Run,stack,sizeof(stack),0);
}
