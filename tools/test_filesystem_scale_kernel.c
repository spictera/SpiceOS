#include "libraries/dos_library.h"
#include <stdint.h>
extern void uart_puts(const char *);
extern int FilesystemMoveTest(DOSLibrary_t *);
#define CHECK(x) do {if(!(x)){uart_puts("FILESYSTEM SCALE FAILED: " #x "\r\n");return;}} while(0)
static void Name(char *s,unsigned n)
{const char *p="/Scale/file000";unsigned i=0;while((s[i]=p[i]))i++;s[i-3]='0'+n/100;s[i-2]='0'+n/10%10;s[i-1]='0'+n%10;}
void FilesystemScaleTest(DOSLibrary_t *dos)
{
    int result=dos->CreateDir("/Scale");CHECK(result==DOS_OK||result==DOS_EEXIST);
    for(unsigned i=0;i<220;i++){
        char name[32];Name(name,i);DOSFile_t *f=dos->OpenFile(name,DOS_MODE_WRITE);CHECK(f);
        uint32_t value=i*7919+13;CHECK(dos->WriteFile(f,&value,4)==4);CHECK(dos->CloseFile(f)==DOS_OK);
    }
    uart_puts("Filesystem scale: catalog grew past 64 entries\r\n");
    DOSFile_t *files[48];
    for(unsigned i=0;i<48;i++){char name[32];Name(name,i);files[i]=dos->OpenFile(name,DOS_MODE_READ);CHECK(files[i]);}
    for(unsigned i=0;i<48;i++){uint32_t value=0;CHECK(dos->ReadFile(files[i],&value,4)==4&&value==i*7919+13);CHECK(dos->CloseFile(files[i])==DOS_OK);}
    DOSDirectory_t *dirs[12];for(unsigned i=0;i<12;i++){dirs[i]=dos->OpenDir("/Scale");CHECK(dirs[i]);}
    for(unsigned i=0;i<12;i++){unsigned count=0;SpiceFSFileInfo_t entry;while((result=dos->ReadDir(dirs[i],&entry))==1)count++;CHECK(result==0&&count==220);CHECK(dos->CloseDir(dirs[i])==DOS_OK);}
    uart_puts("Filesystem scale: 48 files, 12 directories, all 220 entries enumerated\r\n");
    DOSFile_t *large=dos->OpenFileFlags("/large.bin",DOS_OPEN_READ|DOS_OPEN_WRITE|DOS_OPEN_CREATE|DOS_OPEN_TRUNC,0);CHECK(large);
    uint64_t offset=9*1024*1024+123;CHECK(dos->SeekFile(large,offset,0)==(int64_t)offset);
    const char tail[]="large ranged write";CHECK(dos->WriteFile(large,tail,sizeof(tail))==sizeof(tail));
    CHECK(dos->SeekFile(large,offset-7,0)==(int64_t)offset-7);
    unsigned char readback[sizeof(tail)+7];CHECK(dos->ReadFile(large,readback,sizeof(readback))==sizeof(readback));
    for(unsigned i=0;i<7;i++)CHECK(readback[i]==0);
    for(unsigned i=0;i<sizeof(tail);i++)CHECK(readback[i+7]==(unsigned char)tail[i]);
    uint64_t size=0;CHECK(dos->FileSize(large,&size)==DOS_OK&&size==offset+sizeof(tail));
    CHECK(dos->CloseFile(large)==DOS_OK);
    CHECK(dos->ReplaceFile("/replace.txt","long old contents",17)==DOS_OK);
    CHECK(dos->ReplaceFile("/replace.txt","new",3)==DOS_OK);
    DOSFile_t *replaced=dos->OpenFile("/replace.txt",DOS_MODE_READ);CHECK(replaced);
    char small[8]={0};CHECK(dos->ReadFile(replaced,small,8)==3&&small[0]=='n'&&small[1]=='e'&&small[2]=='w');CHECK(dos->CloseFile(replaced)==DOS_OK);
    uart_puts("Filesystem scale: sparse file beyond 8 MiB, range reads and atomic replacement passed\r\n");
    CHECK(FilesystemMoveTest(dos));
    uart_puts("Filesystem scale: all checks passed\r\n");
}
