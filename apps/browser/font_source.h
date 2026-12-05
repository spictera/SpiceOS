#ifndef BROWSER_FONT_SOURCE_H
#define BROWSER_FONT_SOURCE_H
#include <stddef.h>
#include <libcss/font_face.h>
/* FreeType is built with SFNT/CFF/WOFF1/WOFF2. Do not download explicitly unsupported
 * formats, and recognize legacy EOT URLs without a format() hint. */
static inline int BrowserFontSourceSupported(css_font_face_format format,const char *url,size_t size)
{
    if(format!=CSS_FONT_FACE_FORMAT_UNSPECIFIED &&
       !(format&(CSS_FONT_FACE_FORMAT_OPENTYPE|CSS_FONT_FACE_FORMAT_WOFF|CSS_FONT_FACE_FORMAT_WOFF2)))return 0;
    size_t end=0;while(end<size&&url[end]!='?'&&url[end]!='#')end++;
    const char *unsupported[]={".eot",".svg"};
    for(unsigned i=0;i<sizeof(unsupported)/sizeof(unsupported[0]);i++){
        const char *suffix=unsupported[i];size_t length=0;while(suffix[length])length++;
        if(end<length)continue;
        size_t k=0;for(;k<length;k++){char c=url[end-length+k];if(c>='A'&&c<='Z')c+=32;if(c!=suffix[k])break;}
        if(k==length)return 0;
    }
    return 1;
}
#endif
