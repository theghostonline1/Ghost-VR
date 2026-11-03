#include <stdio.h>
#include "psvr1_optics.h"

static int fails;

static void near(const char *what, float got, float want, float tol) {
  if (got < want - tol || got > want + tol) {
    printf("FAIL %s: %f, want %f\n", what, got, want);
    fails++;
  }
}

int main(void) {
  /* the blue channel's visible region spans Sony's reported field of view (left eye: out = -x) */
  float minx = 0, maxx = 0, miny = 0, maxy = 0;
  for (int i = 0; i <= 1200; i++)
    for (int j = 0; j <= 1200; j++) {
      float tx = -1.4f + 2.8f * i / 1200, ty = -1.4f + 2.8f * j / 1200;
      if (!psvr1_visible(0, PSVR1_BLUE, tx, ty))
        continue;
      minx = tx < minx ? tx : minx, maxx = tx > maxx ? tx : maxx;
      miny = ty < miny ? ty : miny, maxy = ty > maxy ? ty : maxy;
    }
  near("blue out", -minx, 1.20743f, 0.006f);
  near("blue in", maxx, 1.181346f, 0.006f);
  near("blue top", -miny, 1.262872f, 0.004f);
  near("blue bottom", maxy, 1.262872f, 0.004f);
  /* the centre shows, the picture's corners and the middle row's outer edge never did */
  if (!psvr1_visible(0, PSVR1_RED, 0, 0) || psvr1_visible(0, PSVR1_RED, -1.15f, 1.2f) ||
      psvr1_visible(0, PSVR1_RED, -1.15f, 0.0f) || !psvr1_visible(0, PSVR1_RED, -1.05f, 0.0f)) {
    printf("FAIL centre/corner/side\n");
    fails++;
  }
  /* the eyes mirror each other */
  if (psvr1_visible(0, PSVR1_RED, -1.07f, 0.1f) != psvr1_visible(1, PSVR1_RED, 1.07f, 0.1f)) {
    printf("FAIL mirror\n");
    fails++;
  }
  printf("%s: test_psvr1_optics (blue box out %.4f in %.4f up %.4f down %.4f)\n", fails ? "FAIL" : "ok",
         -minx, maxx, -miny, maxy);
  return fails != 0;
}
