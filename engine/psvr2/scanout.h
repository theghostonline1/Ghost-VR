/* SPDX-License-Identifier: GPL-3.0-or-later
 * CPU -> display visibility, from Ghostlight eng_agc_runtime_cache_flush
 * and its streamed scanout stores. All writers fence before SetParam.
 */
#pragma once
#include <stdint.h>
#include <string.h>
#if defined(PROSPERO) && defined(__SSE2__)
#include <emmintrin.h>
#endif

static inline void gv_flush_display(const void *p,size_t bytes)
{
#if defined(PROSPERO) && defined(__SSE2__)
    const uint8_t *at=(const uint8_t *)((uintptr_t)p & ~(uintptr_t)63);
    const uint8_t *end=(const uint8_t *)p+bytes;
    for(;at<end;at+=64)_mm_clflush(at);
    _mm_mfence();
#else
    (void)p;(void)bytes;
#endif
}

static inline void gv_stream_rows(uint32_t *dst,const uint32_t *src,int pitch,
                                  int x,int width,int first,int end)
{
#if defined(PROSPERO) && defined(__SSE2__)
    /* The native renderer hands us whole aligned scanlines. The display
     * only reads the registered buffers. Its source is always private. */
    if(!(((uintptr_t)dst | (uintptr_t)src | (uintptr_t)((pitch|x|width)*4))&15u)){
        for(int y=first;y<end;y++){
            const size_t offset=(size_t)y*pitch+x;
            const __m128i *in=(const __m128i *)(src+offset);
            __m128i *out=(__m128i *)(dst+offset);
            for(int i=0;i<width/4;i++)_mm_stream_si128(out+i,_mm_load_si128(in+i));
        }
        _mm_sfence();
        return;
    }
#endif
    for(int y=first;y<end;y++){
        const size_t offset=(size_t)y*pitch+x;
        memcpy(dst+offset,src+offset,(size_t)width*4);
        gv_flush_display(dst+offset,(size_t)width*4);
    }
}

/* Finish a private row directly into its assigned VideoOut band.
 * The owner never reads a display buffer. Fence once per completed band. */
static inline void gv_stream_line(uint32_t *dst,const uint32_t *src,int width)
{
#if defined(PROSPERO) && defined(__SSE2__)
    if(!(((uintptr_t)dst | (uintptr_t)src | (uintptr_t)(width*4))&15u)){
        for(int x=0;x<width;x+=4)
            _mm_stream_si128((__m128i *)(dst+x),_mm_load_si128((const __m128i *)(src+x)));
        return;
    }
#endif
    memcpy(dst,src,width*sizeof *src);
    gv_flush_display(dst,width*sizeof *src);
}

static inline void gv_stream_finish(void)
{
#if defined(PROSPERO) && defined(__SSE2__)
    _mm_sfence();
#endif
}
