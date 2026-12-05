#ifndef WB_LVGL_PIXEL_COPY_H
#define WB_LVGL_PIXEL_COPY_H
#include "src/draw/sw/blend/lv_draw_sw_blend_private.h"
#include <stdint.h>


/* LVGL's supported blend hook: opaque 32-bit pixel rows carry no capabilities.
 * Use word copies even when source/destination differ in 16-byte alignment;
 * leave pointer-bearing objects to the normal tag-preserving memcpy. */
static inline lv_result_t WB_CopyOpaquePixels(lv_draw_sw_blend_image_dsc_t *dsc,
                                               unsigned dest_size,unsigned src_size)
{
    if(dest_size!=4||src_size!=4)return LV_RESULT_INVALID;
#ifdef __CHERI_PURE_CAPABILITY__
    uint64_t dest_address=__builtin_cheri_address_get(dsc->dest_buf);
    uint64_t source_address=__builtin_cheri_address_get(dsc->src_buf);
#else
    uintptr_t dest_address=(uintptr_t)dsc->dest_buf;
    uintptr_t source_address=(uintptr_t)dsc->src_buf;
#endif
    if((dest_address|source_address|(uint32_t)dsc->dest_stride|
        (uint32_t)dsc->src_stride)&3)return LV_RESULT_INVALID;
    typedef uint32_t pixel_word_t __attribute__((may_alias));
    uint8_t *dest=dsc->dest_buf;
    const uint8_t *source=dsc->src_buf;
    for(int32_t y=0;y<dsc->dest_h;y++){
        pixel_word_t *out=(pixel_word_t *)dest;
        const pixel_word_t *in=(const pixel_word_t *)source;
        int32_t x=0;
        for(;x+4<=dsc->dest_w;x+=4){
            out[x]=in[x];out[x+1]=in[x+1];
            out[x+2]=in[x+2];out[x+3]=in[x+3];
        }
        for(;x<dsc->dest_w;x++)out[x]=in[x];
        dest+=dsc->dest_stride;source+=dsc->src_stride;
    }
    return LV_RESULT_OK;
}
#define LV_DRAW_SW_RGB888_BLEND_NORMAL_TO_RGB888(d,ds,ss) WB_CopyOpaquePixels(d,ds,ss)
#define LV_DRAW_SW_RGB888_BLEND_NORMAL_TO_ARGB8888(d,ss) WB_CopyOpaquePixels(d,4,ss)
#endif
