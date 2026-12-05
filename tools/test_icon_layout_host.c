#include <assert.h>
#include <stdio.h>
#include "icon_layout.h"
int main(void)
{
 _Alignas(16) uint8_t data[24+72*2]={0};WB_LayoutHeader *h=(WB_LayoutHeader *)data;WB_IconPosition *p=(WB_IconPosition *)(h+1);
 memcpy(h->magic,"WBICON1",8);h->version=1;h->count=2;
 strcpy(p[0].name,"Drawer");p[0].x=140;p[0].y=82;strcpy(p[1].name,"song.mod");p[1].x=4;p[1].y=240;
 h->checksum=WB_LayoutChecksum(data,sizeof(data));assert(WB_LayoutValid(data,sizeof(data)));
 for(size_t n=0;n<sizeof(data);n++)assert(!WB_LayoutValid(data,n));
 p[0].x=-1;h->checksum=WB_LayoutChecksum(data,sizeof(data));assert(!WB_LayoutValid(data,sizeof(data)));p[0].x=140;
 memset(p[0].name,'x',64);h->checksum=WB_LayoutChecksum(data,sizeof(data));assert(!WB_LayoutValid(data,sizeof(data)));
 strcpy(p[0].name,"a/b");h->checksum=WB_LayoutChecksum(data,sizeof(data));assert(!WB_LayoutValid(data,sizeof(data)));
 strcpy(p[0].name,"Drawer");p[1].y=INT32_MAX;h->checksum=WB_LayoutChecksum(data,sizeof(data));assert(!WB_LayoutValid(data,sizeof(data)));
 p[1].y=240;h->count=UINT32_MAX;h->checksum=WB_LayoutChecksum(data,sizeof(data));assert(!WB_LayoutValid(data,sizeof(data)));
 puts("PASS: layout positions, checksum, complete truncation sweep, invalid names, counts and coordinate bounds");
}
