/* SPDX-License-Identifier: GPL-3.0-or-later
 * Adapted from Ghostlight, eng_agc_runtime.c. One static shader, one
 * private register plan and three headset targets. The TV owns AGC init. */
#pragma once
/* Where each [ResourceMapping] pointer goes in the user-SGPR block, copied
 * from the compiled pipeline's PAL metadata. Callers writing user data must
 * read these rather than hardcoding dword indices. */
typedef struct eng_agc_user_data_layout {
    uint32_t vs_count;
    uint32_t ps_count;
    int32_t  vs_const_table_dword;
    int32_t  vs_vertex_table_dword;
    /* The blur pipe's BlurConstants live in the fragment stage, so its const
     * table has a PS slot; ui/video pipes leave this at -1. */
    int32_t  ps_const_table_dword;
    int32_t  ps_texture_table_dword;
} eng_agc_user_data_layout_t;

typedef struct eng_agc_pipeline {
    void            *vs_shader;
    void            *ps_shader;
    eng_agc_user_data_layout_t user_data;
    /* From the compiled pipeline's PAL metadata: which of the automatic
     * user-data values (base vertex / base instance / draw index) the shader
     * consumes. sceAgcDcbDrawIndex/DrawIndexAuto need it to emit the matching
     * packet; the psbc path passed a hardcoded 0 and 2. */
    uint64_t         draw_modifier;
    SceAgcRegister  *cx_regs;
    uint32_t         cx_reg_count;
    SceAgcRegister  *sh_regs;
    uint32_t         sh_reg_count;
    SceAgcRegister  *uc_regs;
    uint32_t         uc_reg_count;
    int              valid;
} eng_agc_pipeline_t;
static int compile_agc_pipeline(eng_agc_pipeline_t *pipe, uint8_t *storage_base,
                                size_t capacity,
                                const eng_agc_shader_metadata_t *meta)
{
    pipe->vs_shader = NULL;
    pipe->ps_shader = NULL;
    pipe->cx_reg_count = 0;
    pipe->sh_reg_count = 0;
    pipe->uc_reg_count = 0;
    pipe->draw_modifier = 0;
    pipe->valid = 0;

    if (!meta || !meta->gs_isa || !meta->ps_isa)
        return -1;

    const uint32_t gs_bytes = meta->gs_isa_bytes + ENG_AGC_SHADER_FOOTER_BYTES;
    const uint32_t ps_bytes = meta->ps_isa_bytes + ENG_AGC_SHADER_FOOTER_BYTES;

    /* Everything below lives in direct memory the GPU reads; the whole region
     * is cache-flushed once at the end of eng_agc_runtime_init(). */
    size_t at = 0;
    eng_agc_shader_arena_t *gs_arena = (eng_agc_shader_arena_t *)(storage_base + at);
    at = (at + sizeof(*gs_arena) + 0xffu) & ~(size_t)0xff;
    eng_agc_shader_arena_t *ps_arena = (eng_agc_shader_arena_t *)(storage_base + at);
    at = (at + sizeof(*ps_arena) + 0xffu) & ~(size_t)0xff;

    uint8_t *gs_code = storage_base + at;
    at = (at + gs_bytes + 0xffu) & ~(size_t)0xff;
    uint8_t *ps_code = storage_base + at;
    at = (at + ps_bytes + 0xffu) & ~(size_t)0xff;

    uint8_t *linked_cx = storage_base + at;
    at = (at + 0x1000u + 0xffu) & ~(size_t)0xff;
    uint8_t *linked_uc = storage_base + at;
    at = (at + 0x1000u + 0xffu) & ~(size_t)0xff;
    if (at > capacity || meta->ps_input_cntl_count > 75) return -6;

    if (eng_agc_shader_header_build(gs_arena, ENG_AGC_SHADER_PRE_RASTER,
                                    gs_bytes, meta) != 0 ||
        eng_agc_shader_header_build(ps_arena, ENG_AGC_SHADER_PIXEL,
                                    ps_bytes, meta) != 0) {
        return -2;
    }
    eng_agc_shader_write_code(gs_code, meta->gs_isa, meta->gs_isa_bytes);
    eng_agc_shader_write_code(ps_code, meta->ps_isa, meta->ps_isa_bytes);

    /* sceAgcCreateShader resolves the arena's self-relative pointer fields in
     * place and hands the arena back as the object, so a returned pointer that
     * is not the arena means the header was rejected. */
    int ret = sceAgcCreateShader(&pipe->vs_shader, gs_arena, gs_code);
    if (ret != 0 || pipe->vs_shader != gs_arena) {
        return -3;
    }
    ret = sceAgcCreateShader(&pipe->ps_shader, ps_arena, ps_code);
    if (ret != 0 || pipe->ps_shader != ps_arena) {
        return -4;
    }

    /* 4 = triangle list. */
    ret = sceAgcLinkShaders(linked_cx, linked_uc, NULL,
                            pipe->vs_shader, pipe->ps_shader, 4);
    if (ret != 0) {
        return -5;
    }

    /* Register plan order matches ps5-opengl's append_shader_state and
     * ps5-xash3d's ps5_pipeline_build: the linker's 34 context registers, then
     * the pre-raster stage's 10, then the pixel stage's 9. Read straight out of
     * our own arenas rather than chasing pointers inside the shader object. */
    uint32_t cx_total = 0;
    memcpy(pipe->cx_regs, linked_cx, 34u * sizeof(SceAgcRegister));
    cx_total = 34u;
    memcpy(pipe->cx_regs + cx_total, gs_arena->cx,
           meta->pre_raster_cx_count * sizeof(SceAgcRegister));
    cx_total += meta->pre_raster_cx_count;
    memcpy(pipe->cx_regs + cx_total, ps_arena->cx,
           meta->pixel_cx_count * sizeof(SceAgcRegister));
    cx_total += meta->pixel_cx_count;
    /* SPI_PS_INPUT_CNTL_0..N - the parameter slot and flat/interpolated mode
     * for each pixel-stage input. These cannot go in the arena (its CX array
     * is a fixed 9 for the pixel stage), so they are appended here. */
    if (meta->ps_input_cntl && meta->ps_input_cntl_count &&
        cx_total + meta->ps_input_cntl_count <= 128u) {
        memcpy(pipe->cx_regs + cx_total, meta->ps_input_cntl,
               meta->ps_input_cntl_count * sizeof(SceAgcRegister));
        cx_total += meta->ps_input_cntl_count;
    }
    pipe->cx_reg_count = cx_total;

    memcpy(pipe->sh_regs, gs_arena->sh, 6u * sizeof(SceAgcRegister));
    memcpy(pipe->sh_regs + 6, ps_arena->sh, 6u * sizeof(SceAgcRegister));
    pipe->sh_reg_count = 12u;

    memcpy(pipe->uc_regs, linked_uc, 3u * sizeof(SceAgcRegister));
    pipe->uc_reg_count = 3u;

    pipe->draw_modifier = meta->draw_modifier;
    pipe->user_data = (eng_agc_user_data_layout_t){
        .vs_count = meta->vs_user_sgpr_count,
        .ps_count = meta->ps_user_sgpr_count,
        .vs_const_table_dword = meta->vs_const_table_dword,
        .vs_vertex_table_dword = meta->vs_vertex_table_dword,
        .ps_const_table_dword = meta->ps_const_table_dword,
        .ps_texture_table_dword = meta->ps_texture_table_dword,
    };
    pipe->valid = 1;
    return 0;
}
static int setup_color_target(SceAgcRegister out[16], void *defaults, void *target_addr,
                              uint32_t width, uint32_t height, int comp_swap_alt)
{
    static const uint16_t target_offsets[16] = {
        0x318, 0x31b, 0x31c, 0x31d, 0x31e, 0x31f, 0x321, 0x323,
        0x324, 0x325, 0x390, 0x398, 0x3a0, 0x3a8, 0x3b0, 0x3b8
    };

    SceAgcRegister **blocks = *(SceAgcRegister ***)defaults;
    uint32_t default_count = *(uint32_t *)((uint8_t *)defaults + 0x20);

    if (!blocks || !blocks[0])
        return -1;

    for (uint32_t i = 0; i < 16; ++i) {
        uint32_t candidate;
        out[i] = (SceAgcRegister){target_offsets[i], 0};
        for (candidate = 0; candidate < default_count; ++candidate) {
            if (blocks[0][candidate].offset == target_offsets[i]) {
                out[i].value = blocks[0][candidate].value;
                break;
            }
        }
        if (candidate == default_count)
            return -1;
    }

    uintptr_t target = (uintptr_t)target_addr;
    out[0].value = (uint32_t)(target >> 8);
    out[1].value &= 0xfc001fffu;
    out[2].value = (out[2].value &
                    ~(0x7cu | 0x700u | 0x1800u | 0x10000000u |
                      0x10000u | 0x8000u | 0x40000u | 0x4000u)) |
                   0x28u | 0x8000u | (comp_swap_alt ? 0x800u /* COMP_SWAP = ALT (BGRA) */ : 0u);
    out[3].value &= ~(0x7000u | 0x18000u);
    out[4].value = (out[4].value &
                    ~(0x60u | 0x0cu | 0x00100200u | 0x80000u)) |
                   0x48u;
    out[5].value = out[6].value = out[9].value = 0;
    out[10].value = (out[10].value & 0xffffff00u) | (uint32_t)(target >> 40);
    out[11].value &= 0xffffff00u;
    out[12].value &= 0xffffff00u;
    out[13].value &= 0xffffff00u;
    out[14].value = (height - 1u) | ((width - 1u) << 14);
    out[15].value = (out[15].value &
                     ~(0x1fffu | 0x7c000u | 0x03000000u | 0x44000000u)) |
                    0x6c000u | 0x01000000u | 0x44000000u;
    return 0;
}
