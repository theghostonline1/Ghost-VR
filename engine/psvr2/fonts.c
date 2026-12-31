/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline */
#include "fonts.h"
#include <string.h>

_Static_assert(sizeof(gv_font_entry)==64 && sizeof(GlyphInfo)==16 && sizeof(ExtraGlyph)==20,"fonts.bin holds these as they are");

static bool inside(uint32_t at,size_t need,size_t bytes) { return at%4==0 && at<=bytes && need<=bytes-at; }
static bool drawable(const GlyphInfo *g,const gv_font_entry *e)
{
    const size_t row=((size_t)g->width*e->format+7)/8;
    return g->bitmap_offset<=e->bitmap_bytes && row*g->height<=e->bitmap_bytes-g->bitmap_offset;
}
bool gv_fonts_read(gv_fonts *fonts,const uint8_t *data,size_t bytes)
{
    uint32_t count=0;
    fonts->count=0;
    if(bytes<16 || memcmp(data,"GVRFONT1",8))return false;
    memcpy(&count,data+8,4);
    if(!count || count>GV_FONTS_MAX || !inside(16,count*sizeof(gv_font_entry),bytes))return false;
    const gv_font_entry *entry=(const gv_font_entry *)(const void *)(data+16);
    for(uint32_t i=0;i<count;i++){
        const gv_font_entry *e=entry+i;
        if(!e->family[0] || e->family[31] || !e->pixel_size || e->last<e->first ||
           (e->format!=1 && e->format!=2 && e->format!=4 && e->format!=8))return false;
        const size_t dense=(size_t)(e->last-e->first)+1;
        if(!inside(e->bitmap,e->bitmap_bytes,bytes) || !inside(e->glyphs,dense*sizeof(GlyphInfo),bytes) ||
           !inside(e->extras,e->extras_count*sizeof(ExtraGlyph),bytes))return false;
        const GlyphInfo *glyphs=(const GlyphInfo *)(const void *)(data+e->glyphs);
        const ExtraGlyph *extras=(const ExtraGlyph *)(const void *)(data+e->extras);
        for(size_t k=0;k<dense;k++)if(!drawable(glyphs+k,e))return false;
        for(size_t k=0;k<e->extras_count;k++)
            if(!drawable(&extras[k].info,e) || (k && extras[k].codepoint<=extras[k-1].codepoint))return false;
        fonts->family[i]=e->family;
        fonts->font[i]=(BitmapFont){.bitmap=data+e->bitmap,.glyphs=glyphs,.extras=e->extras_count?extras:NULL,
            .extras_count=e->extras_count,.first=e->first,.last=e->last,.pixel_size=e->pixel_size,
            .line_height=e->line_height,.baseline=e->baseline,.format=(uint8_t)e->format};
    }
    fonts->count=(int)count;
    return true;
}
