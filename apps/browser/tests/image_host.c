/* The vendored decoder takes the address of LVGL's cache handler table;
 * browser allocation ignores it and never reads or mutates the GUI state. */
#include "src/core/lv_global.h"
#include <string.h>
lv_global_t lv_global;
void *lv_memcpy(void *dest,const void *src,size_t n){return memcpy(dest,src,n);}
void lv_memset(void *dest,uint8_t value,size_t n){memset(dest,value,n);}
