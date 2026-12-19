/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * engine_gfx.h: the Graphics settings (vrset.h, the page VRP_GRAPHICS) as the game's own engine has them: shadows, far
 * detail, ambient shadows, reflections, glow, fog, lens effects, texture filtering, the size drawn and the clean-up.
 * Nothing here is about one game: an engine has the same switches in every game made with it.
 *
 *  - Unreal 4 and 5: its console variables, by name (GX_UNREAL below). In a PS4 game the agent sets them through the
 *    engine's own IConsoleVariable::Set (ps4/agent/graphics.c, addresses from engine_rate.h); in a PC game UEVR runs
 *    them as console commands from the profile's user_script.txt (app/ghost-vr/src/data/graphics.js, which holds the
 *    same table: tests/app/test_graphics.mjs compares the two).
 *  - Unity: UnityEngine.QualitySettings, by the names its script functions are registered under (GX_UNITY).
 *
 * Every value is the game's own until its setting is changed, and goes back to it when the setting does. A game that
 * sets one again itself (a level with settings of its own) is heard: that is its own value from then on, and ours goes
 * back on top of it. Two ways out, so nothing fights the game for ever: a variable that won't take our value three
 * times, or that the game changed 40 times, is left alone.
 * Freestanding C11 (the PS4 agent has no libc); tests/ps4/test_graphics.c, test_graphics_real.c. */
#ifndef GV_ENGINE_GFX_H
#define GV_ENGINE_GFX_H

#include <stdint.h>
#include "engine_in.h"
#include "vrset.h"

enum { GX_NONE, GX_UNREAL, GX_UNITY };

/* How a row's value comes from its setting:
 *   SET    a value per choice (1, 2, 3 ...), GX_KEEP: the game's own with that choice
 *   TIMES  the game's own times the setting, OVER: divided by it (1 = untouched)
 *   MINUTES the setting in minutes, as seconds
 * EARLY: from the game's start, not from its first picture in VR. ONCE: as the setting was then, for the whole run. */
#define GX_KEEP (-1000.0f)
enum { GX_SET, GX_TIMES, GX_OVER, GX_MINUTES, GX_HOW = 15, GX_EARLY = 16, GX_ONCE = 32 };

#define GX_UNREAL_TABLE(X) \
    X(SHADOWS, GX_SET, "r.ShadowQuality", 0, 2, 5, 5, 5) \
    X(SHADOWS, GX_SET, "r.Shadow.MaxResolution", GX_KEEP, 512, 1024, 1024, 2048) \
    X(SHADOWS, GX_SET, "r.Shadow.MaxCSMResolution", GX_KEEP, 512, 1024, 2048, 2048) \
    X(SHADOWS, GX_SET, "r.Shadow.CSM.MaxCascades", GX_KEEP, 1, 2, 3, 10) \
    X(SHADOWS, GX_SET, "r.Shadow.RadiusThreshold", GX_KEEP, 0.06, 0.05, 0.03, 0.01) \
    X(SHADOWS, GX_SET, "r.CapsuleShadows", 0, GX_KEEP, GX_KEEP, GX_KEEP, GX_KEEP) \
    X(SHADOWFAR, GX_TIMES, "r.Shadow.DistanceScale", 0, 0, 0, 0, 0) \
    X(OCCLUSION, GX_SET, "r.AmbientOcclusionLevels", 0, 1, 3, 0, 0) \
    X(OCCLUSION, GX_SET, "r.AmbientOcclusionMaxQuality", GX_KEEP, 50, 100, 0, 0) \
    X(OCCLUSION, GX_SET, "r.DistanceFieldAO", 0, 0, GX_KEEP, 0, 0) \
    X(REFLECTIONS, GX_SET, "r.SSR.Quality", 0, 1, 2, 3, 0) \
    X(LUMEN, GX_SET, "r.DynamicGlobalIlluminationMethod", 0, 0, 0, 0, 0) \
    X(LUMEN, GX_SET, "r.ReflectionMethod", 2, 2, 0, 0, 0) \
    X(LUMEN, GX_SET, "r.Shadow.Virtual.Enable", GX_KEEP, 0, 0, 0, 0) \
    X(DETAIL, GX_TIMES, "r.ViewDistanceScale", 0, 0, 0, 0, 0) \
    X(DETAIL, GX_TIMES, "foliage.LODDistanceScale", 0, 0, 0, 0, 0) \
    X(DETAIL, GX_OVER, "r.StaticMeshLODDistanceScale", 0, 0, 0, 0, 0) \
    X(FILTERING, GX_SET | GX_EARLY, "r.MaxAnisotropy", 4, 8, 16, 16, 0) \
    X(FILTERING, GX_SET | GX_EARLY, "r.MipMapLODBias", GX_KEEP, GX_KEEP, GX_KEEP, -0.5, 0) \
    X(DRAWN, GX_TIMES | GX_ONCE, "vr.PixelDensity", 0, 0, 0, 0, 0) \
    X(DRAWN, GX_TIMES | GX_ONCE, "r.ScreenPercentage", 0, 0, 0, 0, 0) \
    X(BLOOM, GX_SET, "r.BloomQuality", 0, 2, 5, 0, 0) \
    X(FOG, GX_SET, "r.VolumetricFog", 0, GX_KEEP, 0, 0, 0) \
    X(FOG, GX_SET, "r.VolumetricFog.GridPixelSize", GX_KEEP, 16, 0, 0, 0) \
    X(FOG, GX_SET, "r.VolumetricFog.GridSizeZ", GX_KEEP, 64, 0, 0, 0) \
    X(FOG, GX_SET, "r.LightShaftQuality", 0, GX_KEEP, 0, 0, 0) \
    X(LENS, GX_SET, "r.MotionBlurQuality", 0, 0, 0, 0, 0) \
    X(LENS, GX_SET, "r.DepthOfFieldQuality", 0, 0, 0, 0, 0) \
    X(LENS, GX_SET, "r.SceneColorFringeQuality", 0, 0, 0, 0, 0) \
    X(LENS, GX_SET, "r.SceneColorFringe.Max", 0, 0, 0, 0, 0) \
    X(LENS, GX_SET, "r.LensFlareQuality", 0, 0, 0, 0, 0) \
    X(LENS, GX_SET, "r.Tonemapper.Quality", 1, 0, 0, 0, 0) \
    X(CLEANUP, GX_MINUTES, "gc.TimeBetweenPurgingPendingKillObjects", 0, 0, 0, 0, 0)

/* X(setting, how, its functions in engine_in.h's unity_gfx, the property, a float?, a value per choice) */
#define GX_UNITY_TABLE(X) \
    X(SHADOWS, GX_SET, GXU_SHADOWS, "shadows", 0, 0, 1, 2, 2, 2) \
    X(SHADOWS, GX_SET, GXU_SHADOWRES, "shadowResolution", 0, GX_KEEP, 0, 1, 2, 3) \
    X(SHADOWS, GX_SET, GXU_CASCADES, "shadowCascades", 0, GX_KEEP, 1, 2, 4, 4) \
    X(SHADOWFAR, GX_TIMES, GXU_SHADOWFAR, "shadowDistance", 1, 0, 0, 0, 0, 0) \
    X(REFLECTIONS, GX_SET, GXU_PROBES, "realtimeReflectionProbes", 0, 0, GX_KEEP, 1, 1, 0) \
    X(DETAIL, GX_TIMES, GXU_LODBIAS, "lodBias", 1, 0, 0, 0, 0, 0) \
    X(FILTERING, GX_SET | GX_EARLY, GXU_ANISO, "anisotropicFiltering", 0, 2, 2, 2, 2, 0)
/* with FILTERING: Texture.SetGlobalAnisotropicFilteringLimits(at least, at most), by choice */
#define GXU_LIMITS_NAME "UnityEngine.Texture::SetGlobalAnisotropicFilteringLimits"
#define GXU_CLASS "UnityEngine.QualitySettings::"

typedef struct {
    short id, how;
    const char *name;
    float v[5];
} gx_unreal_row;
static const gx_unreal_row gx_unreal_rows[] = {
#define GX_ROW(id, how, name, a, b, c, d, e) {VRSET_##id, how, name, {(float)(a), (float)(b), (float)(c), (float)(d), (float)(e)}},
    GX_UNREAL_TABLE(GX_ROW)
#undef GX_ROW
};
typedef struct {
    short id, how, fn, real;
    const char *name;
    float v[5];
} gx_unity_row;
static const gx_unity_row gx_unity_rows[] = {
#define GX_ROW(id, how, fn, name, real, a, b, c, d, e) {VRSET_##id, how, fn, real, name, {(float)(a), (float)(b), (float)(c), (float)(d), (float)(e)}},
    GX_UNITY_TABLE(GX_ROW)
#undef GX_ROW
};
enum { GX_UNREAL_N = sizeof gx_unreal_rows / sizeof gx_unreal_rows[0], GX_UNITY_N = sizeof gx_unity_rows / sizeof gx_unity_rows[0] };

/* what the payload found in this game */
static inline int gx_engine(const struct engine_in *in)
{
    if (in->size != sizeof *in)
        return GX_NONE;
    if (in->con.manager && in->con.set)
        return GX_UNREAL;
    for (int i = 0; i < GXU_N; i++)
        if (in->unity_gfx[i].set)
            return GX_UNITY;
    return GX_NONE;
}

/* an engine has something for this setting */
static inline int gx_in(int engine, int id)
{
    if (engine == GX_UNREAL) {
        for (int i = 0; i < GX_UNREAL_N; i++)
            if (gx_unreal_rows[i].id == id)
                return 1;
    } else if (engine == GX_UNITY) {
        if (id == VRSET_DRAWN) /* the payload's, as the game starts (engine_patch) */
            return 1;
        for (int i = 0; i < GX_UNITY_N; i++)
            if (gx_unity_rows[i].id == id)
                return 1;
    }
    return 0;
}

/* The value a row wants with its setting at x, the game's own being `own`; GX_KEEP: the game's own. */
static inline float gx_want(int how, const float v[5], float x, float def, float own)
{
    if (x == def)
        return GX_KEEP;
    switch (how & GX_HOW) {
    case GX_TIMES:
        return x > 0 ? own * x : GX_KEEP;
    case GX_OVER:
        return x > 0 ? own / x : GX_KEEP;
    case GX_MINUTES:
        return x * 60;
    }
    const int i = (int)(x + 0.5f) - 1;
    return i >= 0 && i < 5 ? v[i] : GX_KEEP;
}

/* a number as Unreal's Set reads it: "5", "0.06", "-0.5", "1.25" (an int variable takes the whole part) */
static inline int gx_text(uint16_t out[24], float v)
{
    int n = 0;
    if (v < 0)
        out[n++] = '-', v = -v;
    const uint32_t t = (uint32_t)((v < 400000.0f ? v : 400000.0f) * 10000.0f + 0.5f), whole = t / 10000;
    uint32_t part = t % 10000, at = 1;
    while (whole / at >= 10)
        at *= 10;
    for (; at; at /= 10)
        out[n++] = (uint16_t)('0' + whole / at % 10);
    if (part) {
        out[n++] = '.';
        for (at = 1000; part; part %= at, at /= 10)
            out[n++] = (uint16_t)('0' + part / at);
    }
    out[n] = 0;
    return n;
}

static inline int gx_near(float a, float b)
{
    const float d = a > b ? a - b : b - a, m = (a < 0 ? -a : a) * 0.0005f;
    return d <= (m > 0.0005f ? m : 0.0005f);
}

/* -- one switch of the engine, followed ------------------------------------------------------------------------- */
typedef struct {
    float own, now, asked; /* the game's own value; what is there since our last write; what we wrote */
    uint8_t ours;          /* now is ours */
    uint8_t refused, changed, left;
} gx_switch;

/* What to write into it now: 1 = *to. `is`: what it says now. */
static inline int gx_follow(gx_switch *s, int how, const float v[5], float x, float def, float is, float *to)
{
    if (s->left)
        return 0;
    if (s->ours && !gx_near(is, s->now)) { /* the game set it itself since */
        s->own = is, s->ours = 0;
        if (++s->changed >= 40)
            return s->left = 1, 0;
    }
    if (!s->ours)
        s->own = is;
    const float want = gx_want(how, v, x, def, s->own);
    if (want == GX_KEEP ? !s->ours : s->ours && !s->refused && gx_near(want, s->asked))
        return 0;
    if (want != GX_KEEP && !s->ours && gx_near(want, is)) /* as the game has it already */
        return 0;
    *to = want == GX_KEEP ? s->own : want;
    return 1;
}

/* After writing `to`: `is` = what it says now. 1 = it took it. */
static inline int gx_wrote(gx_switch *s, float to, float is, int restored)
{
    const int took = gx_near(is, to) || gx_near(is, (float)(int)to); /* an int variable keeps the whole part */
    s->now = is, s->asked = to, s->ours = !restored;
    if (took)
        s->refused = 0;
    else if (++s->refused >= 3)
        s->left = 1;
    return took;
}

#endif
