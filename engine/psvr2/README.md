# Twilight Loft for the Ghost VR launcher

The PS5 launcher opens on TV. With **Settings → In the headset → Twilight Loft** on, the display worker watches for PS VR2 wear. A steady 400 ms reading starts output. Keep looking forward during initial placement. Two seconds off returns to TV. The headset goes blank during a system screen, an invalid pose or a removal. The PS5 remains responsible for play area prompts. Turning Twilight Loft off selects TV.

Use either Sense controller to point and pull its trigger to select. The grips switch tabs, the sticks navigate, and Circle backs out one level. A tap of Options opens Downloads. Hold Options for a second or press the right Sense stick to recenter. The DualSense keeps the TV controls, including trigger paging. Its R3 still means Surprise me.

## What runs where

* `engine/gv_bridge.cpp` wraps the pinned host at entry, input, committed layers and exit. The UI and font atlases render at 2880 × 1620 while TV scanout stays at 1920 × 1080. The regular backdrop uses the TV host's image layers. The loft switches to a transparent software surface. The UI thread publishes a snapshot and its surface bounds together. A three-buffer exchange keeps the stereo worker independent of JS. The TV can show the UI over black while the headset is active.
* `session.c` owns the PS VR2 display and tracked input. It renders two 4096-square logical eyes with a fixed centre density band, requesting 60 stereo pairs per second at 120 Hz output. This is a target. The six workers stream small strips to scanout. Check rendering time in `/data/ghostvr/headset.log` while worn or `/data/ghostvr/loft-last.log` after removal. Draw times exclude presentation and do not establish physical display rate. System overlays, stale input and held triggers cannot be used to select a new target.
* `draw.h` maps each eye into the baked 360° loft. Six losslessly compressed 2560-square RGB faces carry the base lighting. Each has a 256-square depth map in millimetres. The fan halos and moonlight on the rug use the same world coordinates in both eyes. Their slow changes are independent of game art. Translational parallax on the background is approximate and capped at 18 cm. A large lean can stretch details at silhouettes. The cable is part of the bake. The editable tether and launch-light controls live in Blender.
* The headset projects Home's live artwork into the circular window. Its title, navigation, shortcuts and shelves sit at different depths. The window uses the 360-pixel artwork slot from `LoftWindow`. The other tabs keep the header separate from the page. Sheets and dialogs use one intact surface. Rays use the same projected bounds as the eye renderer and the pinned focus manager clips controls through scroll frames. Visible cases are artwork on the shelf surface. The three-dimensional opening-case illustration remains a design concept.
* This build only presents the launcher. No passthrough, room setup, scene scanning or change to the games' OpenXR runtime is included.

## Rebuilding

Start in the GhostVR root on an Apple Silicon Mac with Python 3.12+, Node, npm, Git, GitHub CLI, curl, CMake and LLVM 18. The first run needs network access for the locked dependencies. If PS5_REACT is already set, point it to the checkout below or unset it.

```sh
python3 engine/prepare_app.py
export PS5_REACT="$PWD/engine/out/ps5-react"
source "$PS5_REACT/.venv/bin/activate"
python3 engine/build_app.py
```

The source bundle in `engine/ps5-react/base.bundle` supplies the exact Git revision in `BASE`. The checkout applies the adjacent Ghost VR patch. Its package lock, dependency lock, notices and licences are inside the restored tree. The preparation step follows moved repositories at the original commit IDs and checks the OpenGL archive against its original digest. It extracts just the kit from the checksum-pinned 1.5.3 release if a local kit is absent. A locally built kit is left alone. Kit and compiler caches stay out of Git. The app package is `engine/out/ps5-react/dist/PPSA99480.zip`.

PS5 React — created by half144 and PS5 React contributors. https://github.com/half144/ps5-react

The headset display code adapts the adjacent Ghost-VR launcher work. The five headers in `ghostlight/` are from Ghostlight revision `849112b5efa3e249e04bf7ef0f6904f153d55023`, under GPL v3. The density header comes from app/engine/media/include, with a local correction to centre the high-resolution band. The other four come from app/src.

## Recreating the room asset

The ready-to-use asset is already in `app/ghost-vr/data/loft`. Rebuilding it is optional. Blender 5.3.1 generated the scene. The scene builder requires a fresh background session and an unused destination. Run the packer with Pillow installed.

```sh
BLENDER=/Applications/Blender.app/Contents/MacOS/Blender
"$BLENDER" -b --factory-startup --python-exit-code 1 -P tools/loft/build_loft.py -- engine/out/authoring
"$BLENDER" -b 'engine/out/authoring/Twilight Loft v2.blend' --python-exit-code 1 -P tools/loft/bake.py -- engine/out/loft-bake
python3 tools/loft/pack.py engine/out/loft-bake app/ghost-vr/data/loft/twilight.bin
```

## Checks

```sh
node tests/app/test_loft_pointer.mjs
cc -std=gnu11 -O2 -Wall -Wextra -Werror -fsanitize=address,undefined -Icore -Ipc/ps5xr/runtime/src tests/app/test_loft.c -lz -o engine/out/test-loft
engine/out/test-loft
```

On console, verify TV startup and a return to the same selection, orientation and binocular alignment, including a downward look at the cable. Check both rays, one trigger press per selection, a modal, a scroll, a tab change, recenter, removal and a second wear. Check that the TV-only choice persists. Confirm headset timing and successful shutdown separately from TV rendering. A host capture cannot qualify these hardware behaviours.
