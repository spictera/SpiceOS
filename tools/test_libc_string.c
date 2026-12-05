#include <assert.h>
#include "../string.h"
int main(void)
{
    _Alignas(16) unsigned char a[160], expected[160], copy[160];
    for(unsigned offset=0;offset<32;offset++)for(unsigned n=0;n<=96;n++){
        for(unsigned i=0;i<160;i++)a[i]=expected[i]=(unsigned char)i;
        for(unsigned i=0;i<n;i++)expected[offset+i]=(unsigned char)i;
        assert(memmove(a+offset,a,n)==a+offset);
        assert(!memcmp(a,expected,160));
        for(unsigned i=0;i<160;i++)a[i]=expected[i]=(unsigned char)i;
        for(unsigned i=0;i<n;i++)expected[i]=(unsigned char)(offset+i);
        memmove(a,a+offset,n);assert(!memcmp(a,expected,160));
        memset(copy,0,160);memcpy(copy+offset,a+offset,n);
        assert(!memcmp(copy+offset,a+offset,n));
    }
    for (unsigned src = 0; src < 32; src++)
        for (unsigned dst = 0; dst < 32; dst++)
            for (unsigned n = 0; n <= 96; n++) {
                for (unsigned i = 0; i < 160; i++) a[i] = (unsigned char)i;
                memset(copy, 0xa5, sizeof(copy));
                memcpy(copy + dst, a + src, n);
                for (unsigned i = 0; i < 160; i++)
                    assert(copy[i] == (i >= dst && i - dst < n ? (unsigned char)(src + i - dst) : 0xa5));
            }
    assert(strstr("","")!=0);assert(!strstr("a","ab"));
    const char *abc="abc";assert(strchr(abc,0)==abc+3);
    char text[8];memset(text,1,8);strncpy(text,"x",8);
    assert(text[0]=='x');for(unsigned i=1;i<8;i++)assert(!text[i]);
    assert(strcasecmp("aBc","AbC")==0);
    assert(memcmp("\xff","\x01",1)>0);
    return 0;
}
