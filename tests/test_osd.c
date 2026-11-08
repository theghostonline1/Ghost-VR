// SPDX-License-Identifier: GPL-3.0-or-later
// The debug view's text (core/osd_text.h): glyph pixels white, the box darkened, clipping, both formats.
#include "osd_text.h"
#include <stdio.h>
#include <stdlib.h>
static int fails;
#define EXPECT(what, cond) do { if (!(cond)) { printf("FAIL %s\n", what); fails++; } else printf("ok   %s\n", what); } while (0)
int main(int argc, char **argv) {
  enum { W = 200, H = 40 };
  static uint32_t pix[W * H];
  for (int i = 0; i < W * H; i++) pix[i] = 0xff808080u;
  osd_line(pix, W, W, H, 4, 4, 2, "1x2", OSD_RGBA8);
  /* '1' row 0 is 00100: the third column lit, at (4 + 2 + 2*2, 4 + 2) */
  EXPECT("a lit glyph pixel is white", pix[(4 + 2) * W + 4 + 2 + 4] == 0xffffffffu);
  EXPECT("an unlit pixel in the box is darkened", pix[(4 + 2) * W + 4 + 2] == 0xff202020u);
  EXPECT("outside the box untouched", pix[30 * W + 150] == 0xff808080u);
  EXPECT("box size", osd_width("1x2", 2) == 3 * 12 + 4 && osd_height(2) == 18);
  uint32_t p10 = (512u) | (512u << 10) | (512u << 20) | (3u << 30);
  EXPECT("RGB10A2 darkened per channel", osd_dark(p10, OSD_RGB10A2) == ((128u) | (128u << 10) | (128u << 20) | (3u << 30)));
  osd_line(pix, W, W, H, 190, 30, 3, "CLIPPED", OSD_RGBA8); /* must not write past the picture */
  EXPECT("unknown characters draw as spaces", osd_glyph('~') == osd_glyphs[0] && osd_glyph('r') == osd_glyph('R'));
  if (argc > 1) { /* a picture of every glyph, for a look */
    FILE *f = fopen(argv[1], "wb");
    static uint32_t big[600 * 60];
    for (int i = 0; i < 600 * 60; i++) big[i] = 0xff404040u;
    osd_line(big, 600, 600, 60, 4, 4, 2, "0123456789 ABCDEFGHIJKLMNOPQRSTUVWXYZ", OSD_RGBA8);
    osd_line(big, 600, 600, 60, 4, 30, 2, "RENDER 2978x3037 (OUT 3392x3456) 40.0 FPS +-/:%,", OSD_RGBA8);
    fprintf(f, "P6 600 60 255\n");
    for (int i = 0; i < 600 * 60; i++) { unsigned char c[3] = {big[i] & 255, (big[i] >> 8) & 255, (big[i] >> 16) & 255}; fwrite(c, 1, 3, f); }
    fclose(f);
  }
  printf("%s: %d failed\n", fails ? "test_osd FAILED" : "test_osd ok", fails);
  return fails != 0;
}
