#!/usr/bin/env python3
"""Generate the Workbench Latin-1/Latin Extended-A fallback from bundled DejaVu."""
from pathlib import Path
from PIL import Image,ImageDraw,ImageFont
ROOT=Path(__file__).resolve().parent.parent
font=ImageFont.truetype(str(ROOT/'assets/fonts/DejaVuSans.ttf'),12)
bitmap=[];glyphs=['{.bitmap_index=0,.adv_w=0,.box_w=0,.box_h=0,.ofs_x=0,.ofs_y=0},']
for code in [*range(0xa0,0x180),0x20ac]:
    text=chr(code);left,top,right,bottom=font.getbbox(text,anchor='ls');width,height=right-left,bottom-top
    image=Image.new('L',(max(1,width),max(1,height)));ImageDraw.Draw(image).text((-left,-top),text,font=font,fill=255,anchor='ls')
    values=[(v*3+127)//255 for v in bytes(image.tobytes())] if width and height else []
    glyphs.append('{.bitmap_index=%d,.adv_w=%d,.box_w=%d,.box_h=%d,.ofs_x=%d,.ofs_y=%d},'%(len(bitmap),round(font.getlength(text)*16),width,height,left,-bottom))
    for start in range(0,len(values),4):
        packed=0
        for i in range(4):packed=(packed<<2)|(values[start+i] if start+i<len(values) else 0)
        bitmap.append(packed)
lines=['/* Generated DejaVu Sans 12 Latin-1/Extended-A; see assets/fonts/DejaVu-COPYING. */','#include "lvgl.h"','static const uint8_t bitmap[]={']
lines+= [','.join(map(str,bitmap[i:i+24]))+',' for i in range(0,len(bitmap),24)]
lines+=['};','static const lv_font_fmt_txt_glyph_dsc_t glyphs[]={',*glyphs,'};','static const lv_font_fmt_txt_cmap_t maps[]={','{.range_start=160,.range_length=224,.glyph_id_start=1,.type=LV_FONT_FMT_TXT_CMAP_FORMAT0_TINY},','{.range_start=8364,.range_length=1,.glyph_id_start=225,.type=LV_FONT_FMT_TXT_CMAP_FORMAT0_TINY},','};','static const lv_font_fmt_txt_dsc_t description={.glyph_bitmap=bitmap,.glyph_dsc=glyphs,.cmaps=maps,.cmap_num=2,.bpp=2};','const lv_font_t wb_font_extra={.get_glyph_dsc=lv_font_get_glyph_dsc_fmt_txt,.get_glyph_bitmap=lv_font_get_bitmap_fmt_txt,.line_height=15,.base_line=3,.dsc=&description};','']
(ROOT/'workbench/src/lvgl_font_extra.c').write_text('\n'.join(lines))
print('Generated Latin-1/Extended-A fallback: 225 glyphs, %d bitmap bytes'%len(bitmap))
