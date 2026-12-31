# VR view: the Ghost VR launcher as a room

By JohninNL (Ghost VR PR #26), with Twilight Loft as its first room. It is off by default: **Settings → In the headset → VR view** picks a room, from the next start of the app.

## The choice

It is made once per start, before React and EGL exist, because a room needs three things the TV app doesn't have: a 512 MiB direct-memory heap, a 2880 × 1620 interface with letters baked for it, and the headset modules loaded first.

* `mode.c` reads `/download0/vr-view`. No file is the normal app. The file holds a digit and the room's name, `0twilight`. The digit is how many starts with a room in a row never reached the menu. At two the app opens on the TV and the setting turns itself off (`data/vrview.js`, `settleVrView`), so a room that can't start never locks anybody out.
* The name is the room's file: `twilight` is `data/loft/twilight.bin`. The rooms are the list `VR_VIEWS` in `data/vrview.js`.
* A start without the file runs the TV app as it was: 1920 × 1080, the platform heap, the baked letters, no headset module, no worker, no extra buffers. `tests/app/test_loft_mode.c` and `test_vrview.mjs` check this.
* A start with it takes the direct heap (`gv_direct_heap.h`; refused memory falls back to the TV start), renders at 2880 × 1620 and reads its letters from `data/loft/fonts.bin` (`fonts.c`), which `engine/build_app.py` bakes with `tools/loft/pack_fonts.mjs`.
* JavaScript sees `__ghostvr.loftMode()` on every start, and `loft()`, `loftRoom` and `pointer()` only on a loft start. `ui/resolution.js` tells the two apart by the screen's width.
* The app's `param.json` says it can use PS VR2 (`mark_vr_app` in `build_app.py`), without "VR only", so the TV start needs no headset.

## Adding a room

1. `app/ghost-vr/data/loft/<name>.bin`: six faces and depth, baked from the seat's position at 0, 0, 0 and packed by `tools/loft/bake.py` and `pack.py` (see Recreating the room asset). A name is a to z, 0 to 9 and -.
2. A line in `VR_VIEWS` (`app/ghost-vr/src/data/vrview.js`): the name, what Settings calls it and one sentence.
3. Its picture for Settings, `app/ghost-vr/assets/room-<name>.png`, made by `tools/loft/picture.c`, and a word in `ROOM_PICTURES` in `screens/settings.jsx`. `tests/app/test_vrview.mjs` fails while one of these is missing.
4. A row in the manual, and the maker's name and licence in `tools/contributors.json` when it isn't ours.

**To do once, with the second room:** three things are still drawn at Twilight Loft's own places in every room, in the shader (`engine/shaders/agc/loft.pipe`) and in the software path (`practicals.h`, `draw.h`): the pool of window light on the rug, the two fans of the PC, and the round window with the game's picture. `loft_console_depth` in `draw.h` also flattens the depth around this room's PS5. They need to be the room's own choice, for example flags in the packed file handed to the shader, and the shader built again with `tools/loft/build_shader.sh`. A change of room takes a restart; the panels stand at the same places in every room.

## In the headset

On a loft start the app still opens on the TV and the display worker watches for PS VR2 wear. A steady 400 ms reading starts output. Keep looking forward during initial placement. Two seconds off returns to TV. The headset goes blank during a system screen, an invalid pose or a removal. The PS5 remains responsible for play area prompts. Setting VR view to Off selects TV at once.

Use either Sense controller to point and pull its trigger to select. The grips switch tabs, the sticks navigate, and Circle backs out one level. A tap of Options opens Downloads. Hold Options for a second or press the right Sense stick to recenter. In the loft, L1/R1 change main tabs and L2/R2 cycle the visible Catalog or Library categories. On the TV, L2 and R2 keep paging the list. With Sense controllers, start the trigger pull away from the interface to cycle categories. A pull that begins on a panel stays a pointer click. VR Search follows Ghostlight’s floating keyboard. Triangle inserts a space, Square deletes, L2 toggles case, the touchpad switches symbols and R2 moves to the results. Use the symbol key with Sense. The TV keyboard retains its existing bindings. DualSense R3 still opens Surprise me.

## What runs where

* `engine/gv_bridge.cpp` wraps the pinned host at entry, input, committed layers and exit. On a loft start the UI and font atlases render at 2880 × 1620 while TV scanout stays at 1920 × 1080. The regular backdrop uses the TV host's image layers. The loft switches to a transparent software surface. The UI thread publishes a snapshot and its surface bounds together. A three-buffer exchange keeps the stereo worker independent of JS. Once a placed frame has been successfully submitted, HMD2 mirrors the headset to TV. The normal TV presenter suspends swaps while React keeps processing input and publishing frames. The mirror stops before blanking or leaving VR. On return the TV refreshes the entire surface.
* The headset worker submits its own AGC command buffer, separate from the TV EGL context. Each stereo slot uses one tiled 8192 × 4096 target. A small off-screen draw checks the pipeline before registration. A clean failure of setup or registration selects the six-worker software path. An unretired command buffer stops VR and keeps its allocations until process exit.
* **Settings → In the headset → Eye-tracked detail** controls the gaze service. Each accepted sample is projected through both eye frusta. Blink, invalid readings, repeated samples older than 50 ms and disabled gaze use a fixed central band. If registration with density tables fails, the compositor retries without foveation. AGC expands the full-rate bands to cover the UI planes, so moving your eyes across text should not be needed to sharpen it. The software fallback keeps the smaller pixel budget. Gaze never selects a control or leaves the display worker.
* Six 2560-square faces carry the 360° room (JPEG, quality 95, 4:4:4: about 44 dB against the render, 11 MB in place of 54) with 256-square axial depth in millimetres. The prop colours, lighting, cable and hardware are baked. The workbench fans use rotating blade shading, RGB diffusion rings and a separate visibility map. Window light travels across the rug. Neither effect samples the launcher artwork. Room translation is capped at 18 cm. The PS5 and round table currently use a shared parallax plane with a soft transition. They cannot reveal hidden parts of the room on a lean. Treat this version as the GPU baseline before introducing runtime meshes.
* The circular window uses a dedicated 640-square texture for the selected game or mod. A non-interactive image layer supplies the source pixels. The sky is visible until the selected wallpaper loads and whenever nothing is selected. Covers stay on the cards. Home's title, navigation, shortcuts and shelves sit at different depths. Surprise me uses separate filter, game and shelf planes. The other tabs keep the header separate from the page. The Search keyboard and results use separate planes at 1.20 and 1.46 metres. Game Options uses a centred cover and scrolling action card. Other sheets and dialogs use one intact surface. Rays use the same projected bounds as the eye renderer and the pinned focus manager clips controls through scroll frames. Visible cases are artwork on the shelf surface. The three-dimensional opening-case illustration remains a design concept.
* This build only presents the launcher. No passthrough, room setup, scene scanning or change to the games' OpenXR runtime is included.

## Rebuilding

`engine/build_app.py` builds the app the usual way; it needs `app/ghost-vr/data/loft/twilight.bin` (in the repo) and bakes `fonts.bin` itself. The pinned PS5 React is not changed on disk: `loft_tv` in `build_app.py` rewrites build-local copies, as the app's other hooks do.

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

The room in the repo is made with exactly these commands: everything on the shelves is one of the builder's own procedural shapes. `build_loft.py` also takes outside models (`--ps4`, `--psvr`, `--quest3`, `--quest3s`, `--touch`); a room baked with them may only be published when each model's licence allows it and its maker is credited.

The authoring inputs and packed Blender scene are separate from the app. Reusing the baked asset does not need Blender.

## Checks

```sh
tests/app/run_loft.sh
```

On console, verify TV startup and a return to the same selection, orientation and binocular alignment, including a downward look at the cable. Check both rays, one trigger press per selection, a modal, a scroll, a tab change, recenter, removal and a second wear. Check a start with the switch off: no headset module in the kernel log and the headset left alone. Check that the choice persists, and that two starts killed before the menu bring the TV back. Confirm headset timing and successful shutdown separately from TV rendering. A host capture cannot qualify these hardware behaviours.

## Foreground placement

The PS5 is 3.28 m to the right and 1.64 m ahead of the seated origin, about 63° off centre. The cable and headset anchor use the same coordinate system. The PC headset sits beside the keyboard. The shelves hold the older consoles and headsets.

To inspect the PS5 and pedestal separately, run Blender in background mode with the generated scene, `-P tools/loft/export_dock.py --` and an output GLB path. Only the dock hierarchy is exported. Its root has seat-relative coordinates in metres. The export is an authoring asset. Do not load it over a room that already includes the console and table.
