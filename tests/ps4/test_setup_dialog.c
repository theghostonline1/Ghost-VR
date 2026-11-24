// SPDX-License-Identifier: GPL-3.0-or-later
// TGOVR's PS VR setup dialog (hmd.c, extracted by run.sh): the CommonDialog status as Sony's goes. Both Hatsune
// Miku games (309, 319) wait for INITIALIZED before they open it and stopped after "hmdsetup: Initialize" when it
// read FINISHED; every other game (Neptunia 311, ALTDEUS, Blood & Truth...) opens it straight away.
#include <stdarg.h>
#include <stdio.h>
typedef unsigned char u8;
typedef unsigned int u32;
typedef int s32;
static int fails;
#define EXPECT(what, cond) do { if (!(cond)) { printf("FAIL %s\n", what); fails++; } else printf("ok   %s\n", what); } while (0)
#define LOG_FIRST(counter, n, ...) do { (counter)++; } while (0)
#define CALL_ORIG(type, name, ...) (((type)orig_##name)(__VA_ARGS__))
#define CDLG_STATUS_NONE 0
#define CDLG_STATUS_INITIALIZED 1
#define CDLG_STATUS_RUNNING 2
#define CDLG_STATUS_FINISHED 3
struct hmd_setup_dialog_result { s32 result; };
static struct { s32 user_id; } g_vr;
static void *orig_sceHmdSetupDialogUpdateStatus, *orig_sceHmdSetupDialogTerminate;
#include "setup_dialog_src.inc"

/* Miku's way: Initialize, wait for INITIALIZED, Open, update until FINISHED, GetResult */
static int miku_flow(void) {
  h_sceHmdSetupDialogInitialize();
  int tries = 0;
  while (h_sceHmdSetupDialogGetStatus() != CDLG_STATUS_INITIALIZED)
    if (++tries > 100) return 0; /* stuck, as on the console */
  char param[64] = {0};
  *(s32 *)(param + 56) = 7;
  h_sceHmdSetupDialogOpen(param);
  for (tries = 0; h_sceHmdSetupDialogUpdateStatus() != CDLG_STATUS_FINISHED; )
    if (++tries > 100) return 0;
  struct hmd_setup_dialog_result r = {-1};
  h_sceHmdSetupDialogGetResult(&r);
  h_sceHmdSetupDialogTerminate();
  return r.result == 0 && g_vr.user_id == 7;
}
/* the others: Initialize, Open, poll until FINISHED */
static int straight_flow(void) {
  h_sceHmdSetupDialogInitialize();
  char param[64] = {0};
  h_sceHmdSetupDialogOpen(param);
  int ok = h_sceHmdSetupDialogGetStatus() == CDLG_STATUS_FINISHED && h_sceHmdSetupDialogUpdateStatus() == CDLG_STATUS_FINISHED;
  h_sceHmdSetupDialogTerminate();
  return ok;
}

int main(void) {
  EXPECT("Miku: INITIALIZED after Initialize, then opened and finished", miku_flow());
  EXPECT("the others: opened straight away, FINISHED", straight_flow());
  EXPECT("after Terminate: NONE", h_sceHmdSetupDialogGetStatus() == CDLG_STATUS_NONE);
  EXPECT("a dialog opened before the hooks: its update still reads FINISHED", h_sceHmdSetupDialogUpdateStatus() == CDLG_STATUS_FINISHED);
  printf("%s: test_setup_dialog\n", fails ? "FAIL" : "ok");
  return fails != 0;
}
