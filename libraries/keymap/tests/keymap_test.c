#include "../keymap.h"
#include <assert.h>
#include <stdio.h>
static uint32_t out[2];
static uint32_t Press(KeymapState *s,unsigned code){unsigned n=KeymapTranslate(s,code,1,out);return n?out[0]:0;}
static void Modifier(KeymapState *s,unsigned code,int down){assert(KeymapTranslate(s,code,down,out)==0);}
int main(void)
{
    KeymapState s,t;KeymapInit(&s,KEYMAP_US);KeymapInit(&t,KEYMAP_SE);
    assert(Press(&s,26)=='['&&Press(&t,26)==0xe5&&Press(&t,39)==0xf6&&Press(&t,40)==0xe4);
    Modifier(&t,42,1);assert(Press(&t,26)==0xc5&&Press(&t,39)==0xd6&&Press(&t,40)==0xc4&&Press(&t,8)=='/');
    Modifier(&t,54,1);Modifier(&t,42,0);assert(Press(&t,52)==':');Modifier(&t,54,0);
    Modifier(&t,58,1);assert(Press(&t,26)==0xc5&&Press(&t,30)=='A');Modifier(&t,58,2);assert(Press(&t,30)=='A');Modifier(&t,42,1);assert(Press(&t,26)==0xe5&&Press(&t,30)=='a');Modifier(&t,42,0);Modifier(&t,58,1);
    Modifier(&t,100,1);assert(Press(&t,3)=='@'&&Press(&t,8)=='{'&&Press(&t,9)=='['&&Press(&t,10)==']'&&Press(&t,11)=='}'&&Press(&t,12)=='\\'&&Press(&t,86)=='|'&&Press(&t,18)==0x20ac);Modifier(&t,100,0);
    assert(Press(&t,13)==0&&Press(&t,18)==0xe9);
    assert(Press(&t,13)==0&&Press(&t,57)==0xb4);
    assert(Press(&t,13)==0);assert(KeymapTranslate(&t,45,1,out)==2&&out[0]==0xb4&&out[1]=='x');
    assert(Press(&t,27)==0&&Press(&t,22)==0xfc);
    assert(Press(&t,13)==0&&Press(&t,14)==0&&Press(&t,18)=='e');
    Modifier(&t,29,1);assert(Press(&t,30)==0);Modifier(&t,100,1);assert(Press(&t,3)=='@');Modifier(&t,100,0);Modifier(&t,29,0);
    Modifier(&t,42,1);assert(Press(&s,30)=='a');Modifier(&t,42,0);
    assert(Press(&t,86)=='<'&&Press(&t,53)=='-'&&Press(&t,83)==','&&Press(&s,83)=='.');
    assert(Press(&t,28)==KEYMAP_ENTER&&Press(&t,103)==KEYMAP_UP);
    assert(KeymapTranslate(&t,26,0,out)==0);
    const struct {KeymapLayout layout;unsigned code;uint32_t unicode;} layouts[]={
        {KEYMAP_NO,39,0xf8},{KEYMAP_DK,39,0xe6},{KEYMAP_DE,21,'z'},{KEYMAP_FR,16,'a'},
        {KEYMAP_ES,39,0xf1},{KEYMAP_IT,39,0xf2},{KEYMAP_PT,39,0xe7}};
    for(unsigned i=0;i<sizeof(layouts)/sizeof(layouts[0]);i++){KeymapInit(&t,layouts[i].layout);assert(Press(&t,layouts[i].code)==layouts[i].unicode);}
    KeymapInit(&t,KEYMAP_UK);Modifier(&t,42,1);assert(Press(&t,4)==0xa3);
    KeymapInit(&t,KEYMAP_PL);Modifier(&t,100,1);assert(Press(&t,30)==0x105&&Press(&t,38)==0x142);
    Modifier(&t,42,1);assert(Press(&t,30)==0x104&&Press(&t,38)==0x141);Modifier(&t,42,0);
    Modifier(&t,58,1);assert(Press(&t,30)==0x104);Modifier(&t,42,1);assert(Press(&t,30)==0x105);
    for(unsigned i=0;i<KEYMAP_COUNT;i++)assert(KeymapLayoutFromCode(KeymapLayoutCode((KeymapLayout)i))==(KeymapLayout)i);
    assert(KeymapLayoutFromCode("")==KEYMAP_US&&KeymapLayoutFromCode("s")==KEYMAP_US&&KeymapLayoutFromCode("invalid")==KEYMAP_US);
    KeymapInit(&t,(KeymapLayout)-1);assert(t.layout==KEYMAP_US);
    assert(KEYMAP_TAB>0x10ffff);
    puts("PASS: eleven European layouts, Polish Shift/AltGr/Caps, layout persistence codes and invalid layout handling");
    puts("PASS: US/Swedish maps, Unicode, modifiers, AltGr, caps, dead accents and device isolation");
}
