#include "keymap_preferences.h"
#include "libraries/dos_library.h"
#include "lvgl.h"
#include <proto/exec.h>
#include <exec/execbase.h>
#include <string.h>
static KeymapLayout layout;
static char preference_path[64];
static int IdentifyUser(void)
{
    MessagePort_t *port=CreateMsgPort();if(!port)return 0;
    port->capture_sender_credentials = 1;
    Message_t message={0};uint64_t user=0,group=0,application=0;
    /* Use the existing authenticated message-credential API, rather than
     * inferring an identity from a task name or reading kernel internals. */
    int ok=PutMsg(port,&message)&&GetMsg(port)==&message&&GetMessageCredentials(&message,&user,&group,&application);
    DeleteMsgPort(port);
    if(ok)lv_snprintf(preference_path,sizeof(preference_path),"/ENVARC/sys/keymap-%llu.prefs",(unsigned long long)user);
    return ok;
}
KeymapLayout WB_KeymapLayout(void){return layout;}
void WB_KeymapLoad(void)
{
    layout=KEYMAP_US;
    if(IdentifyUser()){
        DOSLibrary_t *dos=(DOSLibrary_t *)OpenLibrary(DOS_LIBRARY_NAME,DOS_LIBRARY_VERSION);
        if(dos){
            DOSFile_t *file=dos->OpenFile(preference_path,DOS_MODE_READ);
            if(file){char text[64]={0};int64_t n=dos->ReadFile(file,text,sizeof(text)-1);dos->CloseFile(file);
                if(n>0&&!strncmp(text,"layout=",7)){char *end=strchr(text,'\n');if(end)*end=0;layout=KeymapLayoutFromCode(text+7);}
            }
            CloseLibrary(&dos->library);
        }
    }
    WB_KeymapApplyLayout(layout);
}
int WB_KeymapSetLayout(KeymapLayout selected)
{
    if((unsigned)selected>=KEYMAP_COUNT)return 0;
    layout=selected;WB_KeymapApplyLayout(layout);
    if(!preference_path[0])return 0;
    DOSLibrary_t *dos=(DOSLibrary_t *)OpenLibrary(DOS_LIBRARY_NAME,DOS_LIBRARY_VERSION);if(!dos)return 0;
    dos->CreateDir("/ENVARC");dos->CreateDir("/ENVARC/sys");
    DOSFile_t *file=dos->OpenFile(preference_path,DOS_MODE_WRITE);
    int ok=0;
    if(file){char text[16];lv_snprintf(text,sizeof(text),"layout=%s\n",KeymapLayoutCode(layout));ok=dos->WriteFile(file,text,10)==10;ok=dos->CloseFile(file)==DOS_OK&&ok;}
    CloseLibrary(&dos->library);return ok;
}
