// SPDX-License-Identifier: GPL-3.0-or-later
// TGOVR's sceVrTrackerGetPlayAreaWarningInfo (vrtracker.c play_area_at, extracted by run.sh) against Sony's
// libSceVrTracker (PS4 module, 13.60, +0x13470) and Hatsune Miku VR Future Live's camera screen (447, eboot
// +0x2d3f10): with is_distance_data_valid 0 the game rated it "no data" (3) and X did nothing (+0x2de4bb
// stays on 3 only). Head positions are 447's and 451's own ("-> game x y z" lines).
#include <stdio.h>
typedef unsigned char u8;
typedef unsigned int u32;
static int fails;
#define EXPECT(what, cond) do { if (!(cond)) { printf("FAIL %s\n", what); fails++; } else printf("ok   %s\n", what); } while (0)
#include "play_area_src.inc"

/* Miku's rule (eboot +0x2d3f10, tracker ready, headset tracked, call returned 0): 3 no data, 2 out,
 * 1 good, 0 best */
static int miku_rating(int out, int valid, float vertical, float horizontal, const float p[3]) {
  if (out)
    return 2;
  if (!valid)
    return 3;
  float dz = p[2] - 2.0f;
  if (p[0] * p[0] + dz * dz >= 0.25f)
    return 1;
  if ((double)horizontal < 1.5f * 0.388523640736883)
    return 1;
  if ((double)vertical < 1.5f * 0.242827275460552)
    return 1;
  return 0;
}
static int near(float a, float b) { return a - b < 0.001f && b - a < 0.001f; }

int main(void) {
  static const float heads[][3] = {
      {0.0f, 0.0f, 1.5f},          /* the seat */
      {-0.1214f, 0.0614f, 1.4502f}, /* 447 22:19:36 */
      {-0.0166f, 0.0293f, 1.3771f}, /* 447 22:19:43 */
      {-0.0598f, 0.3780f, 1.0344f}, /* 447 22:19:56, leaning in and up */
      {0.0097f, 0.0144f, 1.4629f},  /* 451 22:31:32 */
      {-0.0002f, 0.0174f, 1.3896f}, /* 451 22:31:47 */
  };
  int all_old = 1, all_new = 1, all_in = 1;
  for (unsigned i = 0; i < sizeof heads / sizeof heads[0]; i++) {
    struct play_area a = {0};
    play_area_at(heads[i], &a);
    all_old &= miku_rating(0, 0, 0, 0, heads[i]) == 3; /* the old answer: zeros */
    all_new &= miku_rating(0, a.valid, a.vertical, a.horizontal, heads[i]) < 2;
    all_in &= a.valid && (i == 3 ? a.edge : !a.edge);
  }
  EXPECT("old answer (all zero): Miku rates every logged head 'no data' (3), as 447 stayed on its screen", all_old);
  EXPECT("new answer: Miku rates every logged head good or best, so X goes on", all_new);
  EXPECT("every logged head inside Sony's camera view but 447's lean (0.378 m up at 1.03 m, over top - 0.2: kept in)", all_in);

  struct play_area a;
  play_area_at(heads[0], &a);
  EXPECT("seat: vertical = 1.5 * tan(0.4521) = 0.7285", near(a.vertical, 0.72848f));
  EXPECT("seat: horizontal = z - 0.6 = 0.9 (nearer than the side, 0.9525)", near(a.horizontal, 0.9f));
  const float best[3] = {0.1f, 0.0f, 1.9f};
  play_area_at(best, &a);
  EXPECT("1.9 m out, 0.1 m right: Miku's best", miku_rating(0, a.valid, a.vertical, a.horizontal, best) == 0);
  EXPECT("  vertical 0.9227, horizontal min(1.3, 1.1, 0.9525 - 0.1) = 0.8525", near(a.vertical, 0.92274f) && near(a.horizontal, 0.8525f));
  const float high[3] = {0.0f, 0.6f, 1.5f};
  play_area_at(high, &a);
  EXPECT("0.6 m up at 1.5 m: Sony's would say out (above top - 0.2); kept in, valid, 0.1285 m from the top",
         a.valid && a.edge && near(a.vertical, 0.12848f));
  const float side[3] = {1.2f, 0.0f, 1.5f};
  play_area_at(side, &a);
  EXPECT("1.2 m to the side: out by Sony's rule, horizontal 0 (never below)", a.valid && a.edge && a.horizontal == 0.0f);
  const float close[3] = {0.0f, 0.0f, 0.5f};
  play_area_at(close, &a);
  EXPECT("0.5 m from the camera: out (nearer than 0.6), horizontal 0", a.edge && a.horizontal == 0.0f);
  const float far[3] = {0.0f, 0.0f, 2.8f};
  play_area_at(far, &a);
  EXPECT("2.8 m: inside, horizontal = 3.0 - z = 0.2", !a.edge && near(a.horizontal, 0.2f));
  printf("%s: test_play_area\n", fails ? "FAIL" : "ok");
  return fails != 0;
}
