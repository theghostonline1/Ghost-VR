// TGOVR compositor: one output pixel per thread. The pixel's view tangent picks a texel from each
// of the frame's layers (u = tan * scale + offset, the PS VR reprojection's mapping); layers after
// the first blend over it (alpha * mul + add, only inside the layer's [0,1] square and its cell: a
// near picture's). The result is stored as RGBA16F (linear). GCN (gfx7), assembled by tools/gcn_asm.py.
//
// s[0:1]  constant block (compose.c struct cc)
// s2, s3  workgroup x, y (8x8 threads each)
// v0, v1  thread x, y
//
// struct cc (dwords): 0 V# out (4) | 4 pitch bytes, nlayers, tx0, dtx, ty0, dty, w, h |
//   12 minimum colour r, g, b, pad | 16 + 22k: layer k: T# (8), S# (4), sx, ox, sy, oy, amul, aadd,
//   largest |tan x|, |tan y|, rmul, radd (a round edge: alpha times clamp(|tan| * rmul + radd))
  s_load_dwordx4 s[4:7], s[0:1], 0x0        // V#: the output
  s_load_dwordx8 s[8:15], s[0:1], 0x4       // pitch, nlayers, tx0, dtx, ty0, dty, w, h
  s_load_dwordx4 s[40:43], s[0:1], 0xc      // the game's minimum colour
  s_lshl_b32 s16, s2, 3
  s_lshl_b32 s17, s3, 3
  v_add_i32 v2, vcc, s16, v0                // x
  v_add_i32 v3, vcc, s17, v1                // y
  v_cvt_f32_u32 v4, v2
  v_cvt_f32_u32 v5, v3
  s_waitcnt lgkmcnt(0)
  v_mov_b32 v6, s10
  v_mac_f32 v6, s11, v4                     // tan x = tx0 + x * dtx
  v_mov_b32 v7, s12
  v_mac_f32 v7, s13, v5                     // tan y = ty0 + y * dty
  // layer 0: the base picture
  s_load_dwordx8 s[16:23], s[0:1], 0x10
  s_load_dwordx4 s[24:27], s[0:1], 0x18
  s_load_dwordx4 s[28:31], s[0:1], 0x1c
  s_waitcnt lgkmcnt(0)
  v_mov_b32 v8, s29
  v_mac_f32 v8, s28, v6                     // u
  v_mov_b32 v9, s31
  v_mac_f32 v9, s30, v7                     // v
  image_sample_lz v[10:12], v[8:9], s[16:23], s[24:27] dmask:0x7
  s_waitcnt vmcnt(0)

.macro LAYER base
  s_load_dwordx8 s[16:23], s[0:1], \base
  s_load_dwordx4 s[24:27], s[0:1], \base + 8
  s_load_dwordx8 s[28:35], s[0:1], \base + 12
  s_load_dwordx2 s[44:45], s[0:1], \base + 20
  s_waitcnt lgkmcnt(0)
  v_mov_b32 v8, s29
  v_mac_f32 v8, s28, v6
  v_mov_b32 v9, s31
  v_mac_f32 v9, s30, v7
  image_sample_lz v[13:16], v[8:9], s[16:23], s[24:27] dmask:0xf
  v_cmp_le_f32_e64 s[36:37], 0, v8
  v_cmp_ge_f32_e64 s[38:39], 1.0, v8
  s_and_b64 s[36:37], s[36:37], s[38:39]
  v_cmp_le_f32_e64 s[38:39], 0, v9
  s_and_b64 s[36:37], s[36:37], s[38:39]
  v_cmp_ge_f32_e64 s[38:39], 1.0, v9
  s_and_b64 s[36:37], s[36:37], s[38:39]
  v_cmp_ge_f32_e64 s[38:39], s34, |v6|      // and within the layer's own cell (a near picture's)
  s_and_b64 s[36:37], s[36:37], s[38:39]
  v_cmp_ge_f32_e64 s[38:39], s35, |v7|
  s_and_b64 s[36:37], s[36:37], s[38:39]
  s_waitcnt vmcnt(0)
  v_mov_b32 v17, s33
  v_mac_f32 v17, s32, v16                   // a = alpha * amul + aadd
  v_mul_f32 v22, v6, v6
  v_mac_f32 v22, v7, v7
  v_sqrt_f32 v22, v22                       // r = |tan|
  v_mov_b32 v23, s45
  v_mac_f32 v23, s44, v22                   // r * rmul + radd
  v_max_f32 v23, 0, v23
  v_min_f32 v23, 1.0, v23
  v_mul_f32 v17, v17, v23                   // a round layer's edge (a WideNear near picture)
  v_cndmask_b32_e64 v17, 0, v17, s[36:37]   // outside the layer: nothing
  v_sub_f32 v18, v13, v10
  v_mac_f32 v10, v18, v17
  v_sub_f32 v18, v14, v11
  v_mac_f32 v11, v18, v17
  v_sub_f32 v18, v15, v12
  v_mac_f32 v12, v18, v17
.endm

  s_cmp_lt_u32 s9, 2
  s_cbranch_scc1 store
  LAYER 0x26
  s_cmp_lt_u32 s9, 3
  s_cbranch_scc1 store
  LAYER 0x3c
  s_cmp_lt_u32 s9, 4
  s_cbranch_scc1 store
  LAYER 0x52

store:
  // PS VR's pass ended with a max against the game's minimum colour (SetOutputMinColor), so
  // nothing, inside or outside the lens view, went below it (OLED near-black smear)
  v_max_f32 v10, s40, v10
  v_max_f32 v11, s41, v11
  v_max_f32 v12, s42, v12
  v_cvt_pkrtz_f16_f32_e32 v19, v10, v11
  v_cvt_pkrtz_f16_f32_e64 v20, v12, 1.0
  v_lshlrev_b32 v21, 3, v2                  // x * 8 bytes
  v_mad_u32_u24 v21, v3, s8, v21            // + y * pitch
  buffer_store_dwordx2 v[19:20], v21, s[4:7], 0 offen
  s_waitcnt vmcnt(0) expcnt(0)
  s_endpgm
