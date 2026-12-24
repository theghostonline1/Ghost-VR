/*
 * What a game's gamepad gets, in PS5XR's log (xr_buttons.c buttons_tell_pad), with the null PS VR2 and the host's DualSense
 * samples handed through ps5xr_host_pad as prospero-win's title hands them (patch 0012). Devil May Cry 5 "Controllers aren't
 * working" (700 on 1.4.7, 713 on 1.4.10): 713's Sense pair never connected, so "the Sense controllers are the game's
 * gamepad" never came, and no line said whether the DualSense's presses reached the game; 700's pair was the gamepad,
 * never seen by the cameras, nothing pressed on it, and again no line about the DualSense.
 *
 *   713   no Sense controller, the DualSense pressed: what it held, what the game got, why the pair isn't the gamepad
 *   700   the pair connected and idle: it is the gamepad, nothing pressed on it; a press on it is named
 *   idle  10 s of nothing after a line: no line
 *   off   Sense as gamepad off: said so
 */
#define XR_USE_GRAPHICS_API_VULKAN
#include <vulkan/vulkan.h>
#include <openxr/openxr.h>

#include <stdio.h>
#include <string.h>

#include "ps5xr_host.h"
#include "psvr2_null.h"
#include "xr_buttons.h"
#include "xr_comfort.h"
#include "xr_feel.h"
#include "xr_internal.h"
#include "xr_log.h"
#include "xr_menu.h"
#include "xr_set.h"

static int failures, checks;
#define CHECK(c, ...)                                                                                                \
    do {                                                                                                             \
        checks++;                                                                                                    \
        if (!(c)) {                                                                                                  \
            printf("FAIL %s:%d: ", __FILE__, __LINE__);                                                              \
            printf(__VA_ARGS__);                                                                                     \
            printf("\n");                                                                                            \
            failures++;                                                                                              \
        }                                                                                                            \
    } while (0)

static char log_text[1 << 17];
static size_t log_seen; /* the log's length when the last step began */

/* the log since the step began */
static const char *since(void)
{
    const size_t n = ps5xr_log_tail(log_text, sizeof log_text);
    return log_seen <= n ? log_text + log_seen : log_text;
}
static void step_begins(void) { log_seen = ps5xr_log_tail(log_text, sizeof log_text); }
static unsigned count(const char *text, const char *want)
{
    unsigned n = 0;
    for (const char *p = text; (p = strstr(p, want)); p++)
        n++;
    return n;
}

/* a start as vk_output_start makes it, for a game of this name */
static void start(const char *game)
{
    set_start();
    menu_start();
    feel_start();
    comfort_start();
    buttons_start(game);
}

/* `ms` of the game: the hands read as menu_frame or xrSyncActions reads them, and the DualSense's sample every 16 ms */
static void play(unsigned ms, uint32_t held, uint8_t lx, uint8_t r2)
{
    for (unsigned t = 0; t < ms; t += 16) {
        g_null.ahead_us += 16000;
        psvr2_controller c[2];
        for (int side = 0; side < 2; side++)
            psvr2_get_controller(side, 0, &c[side]);
        menu_controllers(c);
        ps5xr_pad p = {.size = sizeof p, .held = held, .lx = lx, .ly = 128, .rx = 128, .ry = 128, .r2 = r2};
        ps5xr_host_pad(&p);
    }
}

static void sense(int connected, uint32_t right_buttons)
{
    for (int side = 0; side < 2; side++) {
        psvr2_controller *c = &g_null.ctl[side];
        memset(c, 0, sizeof *c);
        c->pose.quat[3] = 1;
        c->connected = connected;
        c->source = connected ? 1 : 0;
        c->buttons = side ? right_buttons : 0;
    }
}

int main(void)
{
    /* 713: the Sense pair never connected; Cross held, the left stick pushed right, R2 pulled */
    sense(0, 0);
    start("dmc5");
    step_begins();
    play(10500, 0x4000, 250, 255);
    const char *t = since();
    CHECK(count(t, "pad: the game's gamepad in 10 s: ") == 1, "713: one line after 10 s:\n%s", t);
    CHECK(strstr(t, "samples of the DualSense; it held cross, sticks up to 0.96 and 0.00, L2 0 R2 255;") != NULL,
          "713: what the DualSense held:\n%s", t);
    CHECK(strstr(t, "the game got cross, sticks up to 0.96 and 0.00, L2 0 R2 255;") != NULL, "713: what the game got:\n%s", t);
    CHECK(strstr(t, "the Sense pair isn't the gamepad: neither Sense controller is connected") != NULL,
          "713: why the pair isn't the gamepad:\n%s", t);

    /* idle: after the window that still had the last half second of Cross, 10 s of nothing are not told */
    play(10000, 0, 128, 0);
    step_begins();
    play(10000, 0, 128, 0);
    CHECK(count(since(), "pad: the game's gamepad") == 0, "idle 10 s: no line:\n%s", since());

    /* 700: the pair connected, never pressed: the game's gamepad, idle; the first window is told even with nothing */
    sense(1, 0);
    start("dmc5");
    step_begins();
    play(10500, 0, 128, 0);
    t = since();
    CHECK(strstr(t, "buttons: the Sense controllers are the game's gamepad (REFramework has no motion controls for it)") != NULL,
          "700: the pair is the gamepad:\n%s", t);
    CHECK(strstr(t, "it held nothing, sticks up to 0.00 and 0.00, L2 0 R2 0; the game got nothing") != NULL &&
              strstr(t, "the Sense pair is the gamepad (a game that knows only a gamepad), nothing pressed on it") != NULL,
          "700: an idle first window is told:\n%s", t);
    /* then A on the right Sense controller: the game gets Cross from it */
    sense(1, PSVR2_BTN_A);
    step_begins();
    play(10500, 0, 128, 0);
    t = since();
    CHECK(strstr(t, "the game got cross,") != NULL && strstr(t, "the Sense pair is the gamepad (a game that knows only a gamepad), added cross") != NULL,
          "700: a press on the pair is named:\n%s", t);

    /* the setting off: said so */
    sense(1, 0);
    start("dmc5");
    float v[VRSET_N];
    memcpy(v, set_values(), sizeof v);
    v[VRSET_GAMEPAD] = 2;
    set_try(v);
    step_begins();
    play(10500, 0x2000, 128, 0);
    t = since();
    CHECK(strstr(t, "it held circle,") != NULL && strstr(t, "the Sense pair isn't the gamepad: Sense as gamepad is off") != NULL,
          "off: said so:\n%s", t);
    set_try(NULL);

    printf(failures ? "pad tell: %d of %d checks failed\n" : "pad tell: ok (%d checks: what the game's gamepad got, and why the Sense pair isn't it)\n",
           failures ? failures : checks, checks);
    return failures != 0;
}
