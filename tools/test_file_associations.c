#include "file_associations.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
int main(void)
{
    WB_Associations *s=WB_AssociationsParse(WB_DefaultAssociations);assert(s);
    assert(!strcmp(WB_AssociationsFind(s,"/Music/SONG.MOD")->program,"MODPlayer"));
    assert(!strcmp(WB_AssociationsFind(s,"/Music/song.mp3")->mime,"audio/mpeg"));
    assert(!strcmp(WB_AssociationsFind(s,"/Videos/a.MPEG")->program,"VideoPlayer"));
    assert(!strcmp(WB_AssociationsFind(s,"/Apps/Signal.WASM")->mime,"application/wasm"));
    assert(!strcmp(WB_AssociationsFind(s,"/Apps/Signal.WASM")->program,"WasmRun"));
    assert(!WB_AssociationsFind(s,"/directory.mp3/noextension"));
    assert(!WB_AssociationsFind(s,"/Music/.mp3"));WB_AssociationsFree(s);
    assert(!WB_AssociationsParse("mp3\taudio/mpeg\tMP3Player\nMP3\taudio/mpeg\tNotes\n"));
    assert(!WB_AssociationsParse("mp3 audio/mpeg MP3Player"));
    assert(!WB_AssociationsParse("../bad\taudio/x\tNotes\n"));
    assert(!WB_AssociationsParse("mp3\tinvalid\tMP3Player\n"));
    s=WB_AssociationsParse("# custom\r\n.tune\taudio/x-mod\tMODPlayer\r\n");assert(s);
    assert(!strcmp(WB_AssociationsFind(s,"custom.TUNE")->program,"MODPlayer"));WB_AssociationsFree(s);
    char *text=calloc(1,100000);assert(text);size_t n=0;
    for(unsigned i=0;i<1000;i++)n+=sprintf(text+n,"ext%u\taudio/x-test\tNotes\n",i);
    s=WB_AssociationsParse(text);assert(s&&WB_AssociationsFind(s,"last.ext999"));
    WB_AssociationsFree(s);free(text);
    puts("PASS: MIME defaults, case folding, custom types, validation and 1000 associations");
}
