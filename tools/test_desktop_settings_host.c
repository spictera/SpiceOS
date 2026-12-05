#include <stdint.h>
#include <assert.h>
#include <stdio.h>
#include <string.h>
#define NETWORKING_SERVICE_H
 typedef struct NetworkIPv4Config {uint8_t address[4],netmask[4],gateway[4],dns[4];} NetworkIPv4Config_t;
#include "networking/settings.h"
#include "native_icon.h"
int main(void)
{
    uint8_t ip[4]={1,2,3,4};
    assert(WB_ParseIPv4("192.168.1.2",ip)&&ip[3]==2);
    const char *bad[]={"","1.2.3","1.2.3.4.5","256.0.0.1","1..3.4","1.2.3.-1","1.2.3.4 ","0000.1.2.3"};
    for(unsigned i=0;i<sizeof(bad)/sizeof(*bad);i++)assert(!WB_ParseIPv4(bad[i],ip));
    NetworkIPv4Config_t c={{10,0,2,15},{255,255,255,0},{10,0,2,2},{10,0,2,3}};
    assert(WB_ValidIPv4Config(&c));c.netmask[2]=253;assert(!WB_ValidIPv4Config(&c));c.netmask[2]=255;c.gateway[2]=3;assert(!WB_ValidIPv4Config(&c));c.gateway[2]=2;c.address[3]=255;assert(!WB_ValidIPv4Config(&c));
    const char *kinds[]={"unknown","drawer","text","mod","audio","video","picture","archive","document","web","program"};
    for(unsigned i=0;i<11;i++){
        char name[128];snprintf(name,sizeof(name),"icons/native/def_%s.icon",kinds[i]);FILE *f=fopen(name,"rb");assert(f);
        uint8_t data[1024];size_t n=fread(data,1,sizeof(data),f);fclose(f);uint32_t out[1024];
        assert(WB_DecodeNativeIcon(data,n,out));
        snprintf(name,sizeof(name),"icons/native/def_%s.info",kinds[i]);f=fopen(name,"rb");assert(f);
        uint8_t info[1024];size_t info_n=fread(info,1,sizeof(info),f);fclose(f);
        assert(info_n==n&&!memcmp(data,info,n)&&WB_DecodeNativeIcon(info,info_n,out));
        for(size_t k=0;k<n;k++)assert(!WB_DecodeNativeIcon(data,k,out));
        data[92]=255;assert(!WB_DecodeNativeIcon(data,n,out));
    }
    puts("PASS: IPv4 parsing/config validation; 11 native DiskObjects; all truncations rejected");
}
