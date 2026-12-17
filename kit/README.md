# Ghost VR kit

The PS VR2 code of [Ghost VR](https://theghostonline.dev/theghostonline/Ghost-VR) on its own, for people who make VR mods for
the PS5. Head tracking, the Sense controllers, hand tracking, eye tracking and the output to the headset, on every firmware
Ghost VR knows. When a firmware is added to Ghost VR, it comes here too: update `src` and `firmware` and your mod has it.

## Try it on your computer

You need a C compiler (Xcode's command line tools on a Mac, gcc or clang on Linux).

```
make run
```

That draws the sample with a made-up headset and leaves `out/hello_vr.ppm`, what both eyes saw, and `out/hello_vr.txt`, its
log. `mac/psvr2_null.h` sets where the made-up head and hands are, so a mod's drawing can be checked without a console.

## What's in it

| | |
|---|---|
| `src/psvr2.h` | What a mod calls. Start here |
| `src/psvr2.c` | How the headset, its tracking and the controllers are driven |
| `src/vr_exports.h` | Where each firmware's headset libraries keep their functions: {HEADSET} |
| `src/warp.h` | The lens tables that put more detail in the middle of the picture |
| `src/gv_modlog.h` | The log of a mod, as [LOG.md](LOG.md) describes it |
| `firmware/firmware.h` | For payloads that change a running PS4 or PS5 game: the places in the system libraries, {PATCHES} |
| `sample/hello_vr.c` | A whole program in one file: start, draw, hand over, stop |
| `mac/` | The made-up headset |

Both tables check before they're used: `vr_exports.h` looks for a known text at its place in the loaded library, and
`firmware.h` has the size and SHA-256 of each library. On a firmware that isn't in them, nothing is guessed and the start fails
with a line in the log.

## On the console

```
export PS5_PAYLOAD_SDK=/opt/ps5-payload-sdk
make ps5
```

That gives `out/ps5/libghostvrkit.a` and `hello_vr.o` to link into your own program. Four things to know:

1. **It runs inside a title**, the game's process or an app of your own. A payload on its own has no right to the headset.
2. **The order matters**: `psvr2_init_output`, `psvr2_output_start`, then for each frame `psvr2_begin_frame`, `psvr2_head`,
   your drawing and `psvr2_submit`. At the end `psvr2_output_stop` and `psvr2_shutdown`, or the next game finds the headset busy.
3. **Draw from the pose you hand over.** `psvr2_submit` takes the head pose the picture was drawn from. The headset moves the
   picture from there to where the head is when it shows.
4. **Buffers are direct memory**, both eyes side by side, RGBA8. The sample shows how to get it.

Hand tracking (`psvr2_hands_enable`) also needs rights that only a jailbroken title can give itself, and the hand models in
place. Ghost VR's `pc/` folder has that part.

## Add your mod to Ghost VR

Put a `ghostvr.json` in your repository and it's in the app for everyone, with your name, your links and your own releases. The
[guide](https://theghostonline.dev/manual/ghost-vr/make-mods.html) has an example for each kind of mod. Questions go in
#workshop on [Discord](https://discord.gg/PU9Er858Qp).

## Licence

GPL-3.0-or-later. Use it in a mod that is under the GPL too, keep the notices in the files, and say where it's from. Thanks to
everyone who sent a firmware's files: their names are with each firmware in #firmwares.

This folder is made by `tools/make_kit.py` in Ghost VR, version {VERSION}. Send changes there.
