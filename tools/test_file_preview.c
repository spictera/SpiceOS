#include "file_preview.h"
#include <assert.h>
#include <string.h>
#include <stdio.h>
int main(void)
{
    char valid[]="Swedish: \xc3\xa5\xc3\xa4\xc3\xb6 \xe2\x82\xac \xf0\x9f\x98\x80\n\t";
    char copy[sizeof(valid)];memcpy(copy,valid,sizeof(valid));WB_SanitizePreview(copy,sizeof(copy)-1);assert(!memcmp(copy,valid,sizeof(copy)));
    char invalid[]={0,1,127,(char)0xc0,(char)0x80,(char)0xed,(char)0xa0,(char)0x80,(char)0xf4,(char)0x90,(char)0x80,(char)0x80,(char)0xe2,(char)0x82};
    WB_SanitizePreview(invalid,sizeof(invalid));for(unsigned i=0;i<sizeof(invalid);i++)assert(invalid[i]=='.');
    char bounds[]={'A',(char)0xf0,'X'};WB_SanitizePreview(bounds,2);assert(bounds[0]=='A'&&bounds[1]=='.'&&bounds[2]=='X');
    puts("PASS: UTF-8 preview, controls, invalid/overlong/truncated sequences and bounded writes");
}
