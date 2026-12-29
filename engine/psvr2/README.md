# Twilight Loft for the Ghost VR launcher

The PS5 launcher opens on TV. With **Settings → In the headset → Twilight Loft** on, the display worker watches for PS VR2 wear. A steady 400 ms reading starts output. Keep looking forward during initial placement. Two seconds off returns to TV. The headset goes blank during a system screen, an invalid pose or a removal. The PS5 remains responsible for play area prompts. Turning Twilight Loft off selects TV.

Use either Sense controller to point and pull its trigger to select. The grips switch tabs, the sticks navigate, and Circle backs out one level. A tap of Options opens Downloads. Hold Options for a second or press the right Sense stick to recenter. On TV and in the loft, L1/R1 change main tabs and L2/R2 cycle the visible Catalog or Library categories. With Sense controllers, start the trigger pull away from the interface to cycle categories. A pull that begins on a panel stays a pointer click. VR Search follows Ghostlight’s floating keyboard. Triangle inserts a space, Square deletes, L2 toggles case, the touchpad switches symbols and R2 moves to the results. Use the symbol key with Sense. The TV keyboard retains its existing bindings. DualSense R3 still opens Surprise me.

## What runs where

* `engine/gv_bridge.cpp` wraps the pinned host at entry, input, committed layers and exit. The UI and font atlases render at 2880 × 1620 while TV scanout stays at 1920 × 1080. The regular backdrop uses the TV host's image layers. The loft switches to a transparent software surface. The UI thread publishes a snapshot and its surface bounds together. A three-buffer exchange keeps the stereo worker independent of JS. Once a placed frame has been successfully submitted, HMD2 mirrors the headset to TV. The normal TV presenter suspends swaps while React keeps processing input and publishing frames. The mirror stops before blanking or leaving VR. On return the TV refreshes the entire surface.
* The headset worker submits its own AGC command buffer, separate from the TV EGL context. Each stereo slot uses one tiled 8192 × 4096 target. A small off-screen draw checks the pipeline before registration. A clean failure of setup or registration selects the six-worker software path. An unretired command buffer stops VR and keeps its allocations until process exit.
* **Settings → In the headset → Eye-tracked detail** controls the gaze service. Each accepted sample is projected through both eye frusta. Blink, invalid readings, repeated samples older than 50 ms and disabled gaze use a fixed central band. If registration with density tables fails, the compositor retries without foveation. AGC expands the full-rate bands to cover the UI planes, so moving your eyes across text should not be needed to sharpen it. The software fallback keeps the smaller pixel budget. Gaze never selects a control or leaves the display worker.
* Six lossless 2560-square faces carry the 360° room with 256-square axial depth in millimetres. The prop colours, lighting, cable and hardware are baked. The workbench fans use rotating blade shading, RGB diffusion rings and a separate visibility map. Window light travels across the rug. Neither effect samples the launcher artwork. Room translation is capped at 18 cm. The PS5 and round table currently use a shared parallax plane with a soft transition. They cannot reveal hidden parts of the room on a lean. Treat this version as the GPU baseline before introducing runtime meshes.
* The circular window uses a dedicated 640-square texture for the selected game or mod. A non-interactive image layer supplies the source pixels. The sky is visible until the selected wallpaper loads and whenever nothing is selected. Covers stay on the cards. Home's title, navigation, shortcuts and shelves sit at different depths. Surprise me uses separate filter, game and shelf planes. The other tabs keep the header separate from the page. The Search keyboard and results use separate planes at 1.20 and 1.46 metres. Game Options uses a centred cover and scrolling action card. Other sheets and dialogs use one intact surface. Rays use the same projected bounds as the eye renderer and the pinned focus manager clips controls through scroll frames. Visible cases are artwork on the shelf surface. The three-dimensional opening-case illustration remains a design concept.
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

The AGC register writer, shader header builder, pipeline setup, LLPC packer and gaze handling adapt Ghostlight revision `a19344c6301492060063a3e4fcfc38d586ea1633`. The app uses the checked-in shader header. After editing `engine/shaders/agc/loft.pipe`, regenerate it with `sh tools/loft/build_shader.sh` using the cached `ps5vr-amdllpc:latest` Docker image. The shader build runs offline.

## Reading headset timings

While worn, read the console's `/data/ghostvr/headset.log`. After removing the headset, use `/data/ghostvr/loft-last.log`. Look for `renderer=agc`, `gpu_rc=0`, `density=1` and an increasing `gaze_frames`. Turn eye-tracked detail off to check that `fixed_frames` advances, then turn it back on. A positive gaze frame count means fresh readings were accepted. Some fixed frames during blinks are expected. The log stores counts, durations and return codes without raw gaze samples.

Check that `mirror_rc=0` and `mirror_frames` advances while worn. Confirm the TV signal and recording separately. `window_frames` counts frames with game art.

Compare `draw_mean_us`, `draw_peak_us`, `draw_over_16667`, `draws` and `draw_interval_us` on the same browsing route. AGC draw times include the GPU completion fence. Neither the draw time nor the request for 60 pairs per second at 120 Hz proves the physical display rate. Separate gaze and fixed mean times include all work in the draw interval. Compare intervals of similar content and duration.

## Recreating the room asset

The ready-to-use asset is already in `app/ghost-vr/data/loft`. Rebuilding it is optional. Blender 5.3.1 generated the scene. The scene builder requires a fresh background session and an unused destination. Run the packer with Pillow installed.

```sh
BLENDER=/Applications/Blender.app/Contents/MacOS/Blender
"$BLENDER" -b --factory-startup --python-exit-code 1 -P tools/loft/build_loft.py -- engine/out/authoring
"$BLENDER" -b 'engine/out/authoring/Twilight Loft v2.blend' --python-exit-code 1 -P tools/loft/bake.py -- engine/out/loft-bake
python3 tools/loft/pack.py engine/out/loft-bake app/ghost-vr/data/loft/twilight.bin
```

The basic scene builder uses procedural stand-ins. To reproduce the hardware gallery from the supplied local art, append these five arguments to the scene builder invocation, after the destination. The PS5 profile uses the measured disc-model proportions and has no external dependency.

| Argument | Local source in the selected directory |
| --- | --- |
| `--ps4` | `source/model.zip` with the original Assimp DAE and shell maps in `textures` |
| `--psvr` | `source/PlaystationVR.fbx` and `textures` for the headset and Move controller. The sensor is discarded. |
| `--quest3` | `source/oculus quest 3.zip` and numbered JPEG maps in `textures` |
| `--quest3s` | `quest-3s-model.fbx` with the visor and strap parts |
| `--touch` | `Q3_controller_full_100k_right.zip` holding the right-hand STL. The left controller is a reflection with corrected winding. |

The authoring inputs and packed Blender scene are separate from the app. Reusing the baked asset does not need Blender.

## Checks

```sh
node tests/app/test_loft_pointer.mjs
cc -std=gnu11 -O2 -Wall -Wextra -Werror -fsanitize=address,undefined -Icore -Ipc/ps5xr/runtime/src tests/app/test_loft.c -lz -o engine/out/test-loft
engine/out/test-loft
```

On console, verify TV startup and a return to the same selection, orientation and binocular alignment, including a downward look at the cable. Check both rays, one trigger press per selection, a modal, a scroll, a tab change, recenter, removal and a second wear. Check that the TV-only choice persists. Confirm headset timing and successful shutdown separately from TV rendering. A host capture cannot qualify these hardware behaviours.

## Foreground placement

The PS5 is 3.28 m to the right and 1.64 m ahead of the seated origin, about 63° off centre. The cable and headset anchor use the same coordinate system. The PC headset sits beside the keyboard. The bottom shelf holds the PS4 and first-generation PS VR set. Quest 3 and Quest 3S occupy the middle and upper shelves.

To inspect the PS5 and pedestal separately, run Blender in background mode with the generated scene, `-P tools/loft/export_dock.py --` and an output GLB path. Only the dock hierarchy is exported. Its root has seat-relative coordinates in metres. The export is an authoring asset. Do not load it over a room that already includes the console and table.
