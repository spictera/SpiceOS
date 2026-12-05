#include <proto/exec.h>
#include <exec/execbase.h>
#include "libraries/network_library.h"
#include "libraries/location_library.h"
#include "devices/platform.audio/audio.h"
#include <string.h>
extern void uart_puts(const char *);
#define CHECK(x) do{if(!(x)){uart_puts("Desktop settings: FAILED " #x "\r\n");return;}}while(0)
void DesktopSettingsTest(void)
{
    NetworkLibrary_t *net=(NetworkLibrary_t *)OpenLibrary(NETWORK_LIBRARY_NAME,NETWORK_LIBRARY_VERSION);CHECK(net);
    NetworkingRequest_t r={.operation=NET_OP_GET_SETTINGS};int result;
    uint64_t start,now;__asm__ volatile("rdtime %0":"=r"(start));
    do{result=net->Request(&r);__asm__ volatile("rdtime %0":"=r"(now));}while(result==NET_ENOTREADY&&now-start<200000000);
    CHECK(result==NET_OK&&(r.flags&NET_SETTING_ENABLED)&&!(r.flags&NET_STATE_WIFI));
    r=(NetworkingRequest_t){.operation=NET_OP_SET_SETTINGS,.flags=NET_SETTING_DHCP};CHECK(net->Request(&r)==NET_OK);
    r=(NetworkingRequest_t){.operation=NET_OP_STATUS};CHECK(net->Request(&r)==NET_ENOTREADY);
    r=(NetworkingRequest_t){.operation=NET_OP_GET_SETTINGS};CHECK(net->Request(&r)==NET_OK&&!(r.flags&NET_SETTING_ENABLED));
    NetworkIPv4Config_t config={{10,0,2,15},{255,255,255,0},{10,0,2,2},{10,0,2,3}};
    r=(NetworkingRequest_t){.operation=NET_OP_SET_SETTINGS,.flags=NET_SETTING_ENABLED,.config=config};CHECK(net->Request(&r)==NET_OK);
    r=(NetworkingRequest_t){.operation=NET_OP_GET_SETTINGS};CHECK(net->Request(&r)==NET_OK&&(r.flags&NET_STATE_IPV4)&&!memcmp(&r.config,&config,sizeof(config)));
    config.netmask[2]=253;r=(NetworkingRequest_t){.operation=NET_OP_SET_SETTINGS,.flags=NET_SETTING_ENABLED,.config=config};CHECK(net->Request(&r)==NET_EINVAL);
    r=(NetworkingRequest_t){.operation=NET_OP_SET_SETTINGS,.flags=NET_SETTING_ENABLED|NET_SETTING_DHCP};CHECK(net->Request(&r)==NET_OK);
    uart_puts("Desktop settings: network disable/static/DHCP and invalid configuration passed\r\n");
    IORequest_t pcm={0},control={0};CHECK(!OpenDevice(AUDIO_DEVICE_NAME,0,&pcm,0));CHECK(!OpenDevice(AUDIO_DEVICE_NAME,AUDIO_CONTROL_UNIT,&control,0));
    control.command=AUDIO_CMD_SET_MASTER;control.offset=32768;control.length=1;CHECK(!DoIO(&control));
    pcm.command=AUDIO_CMD_SET_VOL;pcm.offset=65536;CHECK(!DoIO(&pcm));
    control.command=AUDIO_CMD_GET_MASTER;CHECK(!DoIO(&control)&&control.offset==32768&&control.length==1);
    control.command=AUDIO_CMD_WRITE;CHECK(DoIO(&control)!=0);
    CHECK(!CloseDevice(&control));pcm.command=AUDIO_CMD_POSITION;CHECK(!DoIO(&pcm));CHECK(!CloseDevice(&pcm));
    CHECK(!OpenDevice(AUDIO_DEVICE_NAME,AUDIO_CONTROL_UNIT,&control,0));control.command=AUDIO_CMD_SET_MASTER;control.offset=65536;control.length=0;CHECK(!DoIO(&control));CHECK(!CloseDevice(&control));
    uart_puts("Desktop settings: independent mixer, mute survives player volume, control close preserves PCM passed\r\n");
    LocationLibrary_t *loc=(LocationLibrary_t *)OpenLibrary(LOCATION_LIBRARY_NAME,1);CHECK(loc);LocationSettings_t value;
    CHECK(loc->GetFix(&value)==LOCATION_DISABLED&&!value.enabled);
    value=(LocationSettings_t){.enabled=1};CHECK(!loc->SetSettings(&value));CHECK(loc->GetFix(&value)==LOCATION_UNAVAILABLE);
    value=(LocationSettings_t){1,1,59329300,18068600,1000};CHECK(!loc->SetSettings(&value));CHECK(!loc->GetFix(&value)&&value.latitude_microdegrees==59329300);
    value.latitude_microdegrees=91000000;CHECK(loc->SetSettings(&value)==LOCATION_INVALID);
    value=(LocationSettings_t){0};CHECK(!loc->SetSettings(&value));CHECK(loc->GetFix(&value)==LOCATION_DISABLED&&!value.has_manual_fix);
    uart_puts("Desktop settings: location default-off, manual fix, validation and disable passed\r\n");
    uart_puts("Desktop settings: all checks passed\r\n");
}
