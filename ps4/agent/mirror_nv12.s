// TV mirror for a social screen in YCbCr 4:2:0 (PS4 SCE_VIDEO_OUT_PIXEL_FORMAT_YCBCR420_BT709):
// a luma plane, then Cb Cr interleaved at half size (measured in The Playroom VR's buffers, 11-03),
// BT.709 limited range, to a linear A8R8G8B8 display buffer (bytes B, G, R, A). Same dispatch and
// constant block as mirror.s, plus the chroma T#. GCN (gfx7), assembled by tools/gcn_asm.py.
//
// s[0:1]  constant block (mirror.c struct consts)
// s2, s3  workgroup x, y (8x8 threads each)
// v0, v1  thread x, y
  s_load_dwordx8 s[4:11], s[0:1], 0x0      // T#: luma, 8 bits
  s_load_dwordx4 s[12:15], s[0:1], 0x8     // S#: the game's sampler
  s_load_dwordx4 s[16:19], s[0:1], 0xc     // V#: the output buffer
  s_load_dwordx8 s[20:27], s[0:1], 0x10    // u0 du v0 dv pitch(bytes)
  s_load_dwordx8 s[32:39], s[0:1], 0x18    // T#: chroma, 8_8 (Cb, Cr)
  s_lshl_b32 s28, s2, 3
  s_lshl_b32 s29, s3, 3
  v_add_i32 v2, vcc, s28, v0               // pixel x
  v_add_i32 v3, vcc, s29, v1               // pixel y
  v_cvt_f32_u32 v4, v2
  v_cvt_f32_u32 v5, v3
  s_waitcnt lgkmcnt(0)
  v_mov_b32 v6, s20
  v_mac_f32 v6, s21, v4                    // u
  v_mov_b32 v7, s22
  v_mac_f32 v7, s23, v5                    // v
  image_sample_lz v8, v[6:7], s[4:11], s[12:15] dmask:0x1
  image_sample_lz v[9:10], v[6:7], s[32:39], s[12:15] dmask:0x3
  v_lshlrev_b32 v11, 2, v2
  v_mad_u32_u24 v12, v3, s24, v11          // byte offset
  s_waitcnt vmcnt(0)
  v_subrev_f32 v8, 0x3d808081, v8          // Y - 16/255
  v_mul_f32 v8, 0x3f950a85, v8             // * 255/219
  v_subrev_f32 v9, 0x3f008081, v9          // Cb - 128/255
  v_subrev_f32 v10, 0x3f008081, v10        // Cr - 128/255
  v_mov_b32 v13, v8
  v_mac_f32 v13, 0x3fe5788a, v10           // R = Y + 1.792741 Cr
  v_mov_b32 v14, v8
  v_mac_f32 v14, 0xbe5a569a, v9            // G = Y - 0.213221 Cb
  v_mac_f32 v14, 0xbf086aef, v10           //       - 0.532882 Cr
  v_mov_b32 v15, v8
  v_mac_f32 v15, 0x40073197, v9            // B = Y + 2.112402 Cb
  v_max_f32 v13, 0, v13                    // 0..1
  v_max_f32 v14, 0, v14
  v_max_f32 v15, 0, v15
  v_min_f32 v13, 1.0, v13
  v_min_f32 v14, 1.0, v14
  v_min_f32 v15, 1.0, v15
  v_mul_f32 v13, 0x437f0000, v13           // * 255
  v_mul_f32 v14, 0x437f0000, v14
  v_mul_f32 v15, 0x437f0000, v15
  v_add_f32 v13, 0.5, v13
  v_add_f32 v14, 0.5, v14
  v_add_f32 v15, 0.5, v15
  v_cvt_u32_f32 v13, v13                   // R
  v_cvt_u32_f32 v14, v14                   // G
  v_cvt_u32_f32 v15, v15                   // B
  v_lshlrev_b32 v14, 8, v14
  v_lshlrev_b32 v13, 16, v13
  v_or_b32 v15, v15, v14
  v_or_b32 v15, v15, v13
  v_or_b32 v15, 0xff000000, v15            // opaque
  buffer_store_dword v15, v12, s[16:19], 0 offen
  s_waitcnt vmcnt(0) expcnt(0)
  s_endpgm
