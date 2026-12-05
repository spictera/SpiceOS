#include "libraries/dos_library.h"
#include "services/service.h"
#include "kernel_services.h"
#include <proto/exec.h>
#include <exec/execbase.h>
#include <string.h>
extern void uart_puts(const char *);
#define MCHECK(x) do{if(!(x)){uart_puts("FILESYSTEM MOVE FAILED: " #x "\r\n");return 0;}}while(0)
static SpiceFSMove_t test_moves[3];
static SpiceFSRequest_t meta_request;
static Task_t other_move_task={.tc_Name="filesystem.move.permissions"};
static _Alignas(16) uint8_t other_move_stack[16384];
static volatile uint32_t other_move_done;
static int other_move_result;
static void OtherMove(void)
{
 DOSLibrary_t *library=(DOSLibrary_t *)OpenLibrary(DOS_LIBRARY_NAME,1);
 other_move_result=library?library->MovePaths(test_moves,2):DOS_EIO;
 if(library)CloseLibrary(&library->library);
 __atomic_store_n(&other_move_done,1,__ATOMIC_RELEASE);WakeWord(&other_move_done,1);
}
static int GroupPermission(Service_t *fs,const char *path,unsigned permissions)
{
 memset(&meta_request,0,sizeof(meta_request));meta_request.operation=SPICE_FS_GET_METADATA;strcpy(meta_request.name,path);
 if(SpiceFSCall(fs,&meta_request))return 0;meta_request.operation=SPICE_FS_SET_METADATA;meta_request.metadata.group_permissions=permissions;
 return SpiceFSCall(fs,&meta_request)==SPICE_FS_OK;
}
static int MovePayload(DOSLibrary_t *dos,const char *path)
{
 DOSFile_t *f=dos->OpenFile(path,DOS_MODE_READ);if(!f)return 0;char text[32]={0};
 int ok=dos->ReadFile(f,text,sizeof(text))==12&&!memcmp(text,"move payload",12);dos->CloseFile(f);return ok;
}
static void SetMove(unsigned i,const char *from,const char *to)
{memset(&test_moves[i],0,sizeof(test_moves[i]));strcpy(test_moves[i].source,from);strcpy(test_moves[i].destination,to);}
int FilesystemMoveTest(DOSLibrary_t *dos)
{
 MCHECK(dos->library.version>=DOS_MOVE_LIBRARY_VERSION);
 DOSFile_t *existing=dos->OpenFile("/MoveCase/B/tree/sub/deep.dat",DOS_MODE_READ);
 if(existing){
  dos->CloseFile(existing);MCHECK(MovePayload(dos,"/MoveCase/B/tree/sub/deep.dat"));MCHECK(MovePayload(dos,"/MoveCase/B/a.txt"));
  MCHECK(!dos->OpenFile("/MoveCase/A/a.txt",DOS_MODE_READ));
  uart_puts("Filesystem move: rename, tree and data persisted across reboot\r\n");return 1;
 }
 MCHECK(dos->CreateDir("/MoveCase")==DOS_OK);MCHECK(dos->CreateDir("/MoveCase/A")==DOS_OK);MCHECK(dos->CreateDir("/MoveCase/B")==DOS_OK);
 MCHECK(dos->CreateDir("/MoveCase/A/tree")==DOS_OK);MCHECK(dos->CreateDir("/MoveCase/A/tree/sub")==DOS_OK);
 MCHECK(dos->ReplaceFile("/MoveCase/A/a.txt","move payload",12)==DOS_OK);
 MCHECK(dos->ReplaceFile("/MoveCase/A/a.txt.info","icon metadata",13)==DOS_OK);
 MCHECK(dos->ReplaceFile("/MoveCase/A/tree/sub/deep.dat","move payload",12)==DOS_OK);
 Service_t *fs=FindService(SPICE_FS_SERVICE_NAME);MCHECK(fs);
 memset(&meta_request,0,sizeof(meta_request));meta_request.operation=SPICE_FS_GET_METADATA;strcpy(meta_request.name,"MoveCase/A/a.txt");MCHECK(SpiceFSCall(fs,&meta_request)==SPICE_FS_OK);
 uint64_t identity=meta_request.metadata.object_id,owner=meta_request.metadata.owner_id;
 DOSFile_t *held=dos->OpenFile("/MoveCase/A/a.txt",DOS_MODE_READ);MCHECK(held);
 DOSDirectory_t *held_dir=dos->OpenDir("/MoveCase/A/tree/sub");MCHECK(held_dir);
 SetMove(0,"/MoveCase/A/a.txt","/MoveCase/B/a.txt");SetMove(1,"/MoveCase/A/a.txt.info","/MoveCase/B/a.txt.info");SetMove(2,"/MoveCase/A/tree","/MoveCase/B/tree");
 MCHECK(dos->MovePaths(test_moves,3)==DOS_OK);
 char payload[32]={0};MCHECK(dos->ReadFile(held,payload,sizeof(payload))==12&&!memcmp(payload,"move payload",12));MCHECK(dos->CloseFile(held)==DOS_OK);
 SpiceFSFileInfo_t entry;MCHECK(dos->ReadDir(held_dir,&entry)==1&&!strcmp(entry.name,"deep.dat"));MCHECK(dos->CloseDir(held_dir)==DOS_OK);
 MCHECK(MovePayload(dos,"/MoveCase/B/tree/sub/deep.dat"));MCHECK(!dos->OpenFile("/MoveCase/A/a.txt",DOS_MODE_READ));
 memset(&meta_request,0,sizeof(meta_request));meta_request.operation=SPICE_FS_GET_METADATA;strcpy(meta_request.name,"MoveCase/B/a.txt");MCHECK(SpiceFSCall(fs,&meta_request)==SPICE_FS_OK);
 MCHECK(meta_request.metadata.object_id==identity&&meta_request.metadata.owner_id==owner&&!strcmp(meta_request.metadata.name,"MoveCase/B/a.txt"));
 MCHECK(dos->ReplaceFile("/MoveCase/A/collision","keep",4)==DOS_OK);
 SetMove(0,"/MoveCase/B/a.txt","/MoveCase/A/new.txt");SetMove(1,"/MoveCase/B/a.txt.info","/MoveCase/A/collision");
 MCHECK(dos->MovePaths(test_moves,2)==DOS_EEXIST);MCHECK(!dos->OpenFile("/MoveCase/A/new.txt",DOS_MODE_READ));MCHECK(MovePayload(dos,"/MoveCase/B/a.txt"));
 SetMove(0,"/MoveCase/B/tree","/MoveCase/B/tree/sub/invalid");MCHECK(dos->MovePaths(test_moves,1)==DOS_EINVAL);
 SetMove(0,"/MoveCase/B/tree","/MoveCase/xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx");MCHECK(dos->MovePaths(test_moves,1)==DOS_E2BIG);
 MCHECK(MovePayload(dos,"/MoveCase/B/tree/sub/deep.dat"));
 MCHECK(dos->ReplaceFile("/MoveCase/B/private","private",7)==DOS_OK);
 MCHECK(GroupPermission(fs,"MoveCase/A",SPICE_FS_PERM_ALL));MCHECK(GroupPermission(fs,"MoveCase/B",SPICE_FS_PERM_ALL));
 MCHECK(GroupPermission(fs,"MoveCase/B/a.txt",SPICE_FS_PERM_ALL));MCHECK(GroupPermission(fs,"MoveCase/B/private",0));
 SetMove(0,"/MoveCase/B/a.txt","/MoveCase/A/new.txt");SetMove(1,"/MoveCase/B/private","/MoveCase/A/private");
 MCHECK(ExecSetTaskCredentials(&other_move_task,1002,100,3002));
 MCHECK(AddTask(&other_move_task,OtherMove,other_move_stack,sizeof(other_move_stack),11));
 while(!__atomic_load_n(&other_move_done,__ATOMIC_ACQUIRE))WaitWord(&other_move_done,0);
 MCHECK(other_move_result==DOS_EACCES);MCHECK(MovePayload(dos,"/MoveCase/B/a.txt"));MCHECK(!dos->OpenFile("/MoveCase/A/new.txt",DOS_MODE_READ));
 uart_puts("Filesystem move: atomic group/tree rename, collision and permission rollback, long-path/cycle rejection, stable handles and metadata passed\r\n");return 1;
}
