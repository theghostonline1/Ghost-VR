# Third-party notices

Ghost VR is Copyright (C) 2026 theghostonline and is distributed under the GNU General Public
License v3.0 or later (see `LICENSE`). Its releases carry the components below, each under its own
licence. The texts are in `LICENSES/`. Everything GPL or LGPL that ships is built from the source in
this repository or from the upstream source linked here, at the version given.

PS5 React, created by half144 and PS5 React contributors.
https://github.com/half144/ps5-react

## The app (`Ghost-VR-PPSA99480.zip`)

| Component | Where | License |
| --- | --- | --- |
| PS5 React runtime and QuickJS | the title's `eboot.bin`; its own notices are in the title's `notices/` | GPL-3.0-or-later with the PS5 React attribution term; MIT |
| Playden's Steam client (sign-in, app info, depot download), from [leolobato/playden-ps5](https://github.com/leolobato/playden-ps5) commit 99e7d17, ported; its Steam online handoff, Valve client install and zip reader from commit ff49202 | `engine/playden/` | GPL-3.0-or-later; `content_language.*` and `title_allow_list.h` MIT |
| Playden's Steam host (`steam.exe`), from [leolobato/playden-ps5](https://github.com/leolobato/playden-ps5) commit ff49202 `tools/steam-host`, with its files in the game's bottle under `C:\ghostvr` | `engine/steam-host/`, shipped as `data/kit/steam-host.exe` | GPL-3.0-or-later |
| miniz 3.0.2 (Rich Geldreich, RAD Game Tools, Valve Software) | `engine/playden/third_party/miniz/` | MIT |
| QR Code generator library, Copyright (c) Project Nayuki | `engine/playden/` | MIT |
| LZMA SDK 24.09 (Igor Pavlov) | `engine/playden/` | public domain |
| 7-Zip 26.06's C code (Igor Pavlov) | `engine/third_party/lzma/` | public domain |
| zstd 1.5.6 headers (Meta Platforms) | `engine/playden/` | BSD-3-Clause |
| stb_image, stb_image_write (Sean Barrett) | `engine/third_party/` | MIT or public domain |
| libwebp 1.6.0's decoder (Google), for Nexus Mods' pictures | the title's `eboot.bin`; its notices are the title's `notices/libwebp-COPYING` and `notices/libwebp-PATENTS` | BSD-3-Clause |
| jxrlib, the JPEG XR codec (Copyright © Microsoft Corp.) | `engine/third_party/jxrlib/` | BSD-2-Clause |
| Mozilla's CA certificate list (2026-09-25) | `data/kit/cacert.pem` | MPL-2.0 (notice in the file) |
| Noto Emoji, Noto Sans Symbols 2, Inter | the title's `fonts/` | SIL Open Font License 1.1 |
| Outfit (Copyright 2021 The Outfit Project Authors) | headings, baked into `eboot.bin` | SIL Open Font License 1.1 |
| Unbounded (Copyright 2022 The Unbounded Project Authors) | the name in the logo, drawn as a picture | SIL Open Font License 1.1 |

Steam online downloads Valve's Steam client from Valve on the player's console (client-update.akamai.steamstatic.com). Ghost VR doesn't ship any of Valve's files.

## TGOVR (`tgovr.elf`)

| Component | Where | License |
| --- | --- | --- |
| `pt.c`, `pt.h` from [elfldr](https://github.com/ps5-payload-dev/elfldr) by John Törnblom, changed (registers of a chosen thread, thread list, timed attach) | `ps4/payload/` | GPL-3.0-or-later |
| `fself.c`, a C version of `make_fself.py` from the [PS5 payload SDK](https://github.com/ps5-payload-dev/sdk) (John Törnblom) | `ps4/payload/` | GPL-3.0-or-later |
| `selfpager.c`, `selfpager.h` from [ps5-self-pager](https://github.com/idlesauce/ps5-self-pager) by idlesauce, with the firmware 14.00 to 14.42 case from [JohninNL's fork](https://gitlab.com/johninnld/ps5-self-pager-1360-1442) | `ps4/payload/` | Unlicense |
| PS4 VR structure layouts after [shadPS4](https://github.com/shadps4-emu/shadPS4)'s HLE (hmd, vr_tracker, camera, move, pad) | `ps4/agent/psvr1.h` | GPL-2.0-or-later |
| `rdna2gcn_tables.h`, opcode numbers from LLVM's `llvm-mc` encodings | `ps4/payload/` | Apache-2.0 WITH LLVM-exception |
| EASU (the optional upscaler), a port of `FsrEasuF` from [AMD FidelityFX Super Resolution 1.0](https://github.com/GPUOpen-Effects/FidelityFX-FSR), Copyright (c) 2021 Advanced Micro Devices, Inc. | `ps4/gpu/compose.c` | MIT |
| Sharpen, after [AMD FidelityFX Contrast Adaptive Sharpening](https://github.com/GPUOpen-Effects/FidelityFX-CAS), Copyright (c) 2020 Advanced Micro Devices, Inc. | `ps4/gpu/filter.c` | MIT |
| Smooth edges, after FXAA 3.11 by Timothy Lottes, Copyright (c) 2010-2011 NVIDIA Corporation | `ps4/gpu/filter.c` | its own permissive notice (as is, no warranty) |
| Eye smoothing (`core/gaze.h`) and the PS VR plugin's frame rates (`core/engine_rate.h`), after [SummerLessonVR2](https://github.com/mtp-24/SummerLessonVR2) by mtp | `core/` | GPL-3.0 |
| The console's sensors (`sensors.c`), after [ps5-hwinfo](https://github.com/drakmor/ps5-hwinfo) by drakmor, [ps5upload](https://github.com/phantomptr/ps5upload) by phantomptr and the PS5 payload SDK's samples | `ps4/payload/` | GPL-3.0 |
| Letters of the menu in the headset, made from [Inter](https://github.com/rsms/inter), Copyright 2016 The Inter Project Authors | `core/vrmenu_font.h` | OFL-1.1 |
| DRIVECLUB's cameras, seat, horizon lock, trigger rules and tyre forces, after the VR mode of [DriveClub Recomp](https://github.com/OverkillLabs3/driveclub-recomp) by OverkillLabs3 and contributors (VR: igorexa225), commit 68ed163, with the community's patches for the game in it (kalaposfos, Kravickas, HeyOkay, illusion and others) | `ps4/agent/dc128*`, `ps4/payload/driveclub.c` | GPL-2.0-or-later |
| A racing wheel's forces over USB (`wheel_usb.c`), after `wheel_usb.inc` of [VIVR](https://github.com/thenayr/vivr) by thenayr, commit 7c79aeb | `ps4/payload/` | GPL-3.0-or-later |
| The higher clocks of PS4 games (`core/clocks.h`, `clocks.c`), the graphics clock of PC games (`xr_clock.c`) and what DRIVECLUB needs as on a PS4 Pro, after [NeoEnabler](https://github.com/gasb07/NeoEnabler) v0.8.0 by gasb07 and TheaCriminal, changed 2026-12-28 | `core/`, `ps4/payload/`, `ps4/agent/`, `pc/ps5xr/runtime/src/` | GPL-3.0-only |
| Twilight Loft: how the headset's picture is drawn (AGC, foveation) and the Search keyboard, from Ghostlight by JohninNL (sent in PR #26 under GPL-3.0; no public address known), revisions 849112b5 and a19344c6 | `engine/psvr2/` | GPL-3.0 |
| Reading Titanfall 2's archives: the decoder of [tf2lzham](https://github.com/pg9182/tf2lzham) by pg9182, which is LZHAM, Copyright (c) 2009-2010 Richard Geldreich, Jr., with Respawn's changes; `lzham_platform.h` changed 2026-12-31 | `engine/third_party/lzham/` | MIT |
| [bzip2](https://sourceware.org/bzip2/) 1.0.8, Copyright (C) 1996-2019 Julian Seward | `engine/third_party/bzip2/` | bzip2-1.0.6 |
| PC games that Playden signed in to their publisher: the tile runs as Playden's user (`0026-app-user.patch`), the graphics clock through a file opened before that (`xr_clock.c`) and their tests, from [grinard0's fork](https://github.com/grinard0/Ghost-VR), 2026-12-30 | `pc/vrtitle/patches/`, `pc/ps5xr/runtime/src/`, `tests/` | GPL-3.0-or-later |
| `engine/gv_vpkpatch.c` follows `src/titanfall.rs` of [CircuitLordVRModInstaller](https://github.com/CircuitLord/CircuitLordVRModInstaller) by CircuitLord. The mod itself isn't in here: the app downloads it from its maker's release | `engine/` | MIT |
| SQLite 3.46.1 | `ps4/payload/sqlite/` | public domain |

No Sony software is included. The PS VR2 libraries and the reprojection shader are built on your
console from its own firmware the first time TGOVR runs.

## PC game tiles (`data/kit/shell.zip` in the app)

| Component | License |
| --- | --- |
| [prospero-win](https://github.com/mpereiraesaa/prospero-win) by mpereiraesaa, as Playden's fork [leolobato/prospero-win](https://github.com/leolobato/prospero-win) commit d9c00be: the tile's `eboot.bin` and `bdj.elf` (the second process for Steam online), rebuilt from that source with `pc/vrtitle/patches/0001-prospero-win-vr-title.patch` and `0003-steam-online.patch` | GPL-3.0 |
| [PS5-Lapy-JB-Daemon](https://github.com/mpereiraesaa/PS5-Lapy-JB-Daemon) (Copyright (c) 2026 Arksama, Team PHU), as in Playden's `third_party` (commit 66ab4f1), built for the `FAKE79` title rule | MIT |
| prospero-win's `libc.prx` from Playden's runtime kit 0.28 | as in that kit |

## The PC runtime (`runtime-kit021-*.zip`; `runtime-pw020-*.zip` and `runtime-kit012-*.zip` on v0.9.0-beta)

Downloaded by the app the first time a PC game needs it. Each runtime carries prospero-win's own
`LICENSE`, `LICENSES/`, `THIRD_PARTY.md` and `SOURCES.txt` in `licenses/prospero-win/`, which cover
what its package ships: Wine (LGPL-2.1-or-later), Mesa and RADV (MIT), DXVK (zlib), GnuTLS
(LGPL-2.1-or-later), llvm-mingw's runtime and the rest. `kit021` also carries the runtime kit's own
licence files and `SOURCES.md` in `licenses/runtime-kit/` (vkd3d-proton, GStreamer, FFmpeg, Wine Mono
and the rest of what the kit ships).

| Component | License |
| --- | --- |
| Wine from [Playden](https://github.com/leolobato/playden-ps5)'s runtime kit 0.21 (`kit021`): Playden's prospero-win fork, [leolobato/prospero-win](https://github.com/leolobato/prospero-win) commit 5bd69cc; `ntdll.prx` patched by `pc/vrtitle/patch_ntdll_runs.py` and `patch_ntdll_unregister.py`, `kernel32.dll` by `patch_kernel32.py`, with the kit's [DXVK](https://github.com/doitsujin/dxvk) 2.6.2 and [vkd3d-proton](https://github.com/HansKristian-Work/vkd3d-proton) 3.0.1 | LGPL-2.1-or-later; zlib; LGPL-2.1-or-later |
| Wine from [Playden](https://github.com/leolobato/playden-ps5)'s runtime kit 0.12 (`kit012`, for Quest games): Playden's prospero-win fork, [leolobato/prospero-win](https://github.com/leolobato/prospero-win) commit f729534, on Wine 490f6d5; `ntdll.prx` and `kernel32.dll` patched by `pc/vrtitle/patch_ntdll_runs.py` and `patch_kernel32.py` | LGPL-2.1-or-later |
| [PC5](https://github.com/bornaradusin/PC5) v1.0.0 template prefix, with [DXVK](https://github.com/doitsujin/dxvk) 2.6.2-prospero2 and [VKD3D-Proton](https://github.com/HansKristian-Work/vkd3d-proton) 2.14.1 | LGPL-2.1; zlib; LGPL-2.1-or-later |
| [gbe_fork](https://github.com/Detanup01/gbe_fork) release-2026_09_27, `steam_api64.dll`, unmodified, with its `LICENSE` beside it | LGPL-3.0 |
| wineopenxr (this repo, `pc/wineopenxr/`), after Proton's design; `include/dxvk-interop.h` and `include/vkd3d-proton-interop.h` copied from [Proton](https://github.com/ValveSoftware/Proton) commit e91ca2b | GPL-3.0-or-later; LGPL-2.1-or-later (the two headers) |
| Picture settings, eye smoothing, sensors and the menu's letters in `wineopenxr.prx`: the same pieces as in TGOVR above (CAS, FSR 1's EASU, FXAA 3.11, `core/gaze.h`, `core/vrmenu_font.h`) | MIT; FXAA's own notice; GPL-3.0; OFL-1.1 |
| `amd_fidelityfx_upscaler_dx12.dll`, Ghost VR's own upscaler under the name games load (this repo, `pc/upscale/`, in `data/kit/upscale.zip`), with the interface headers of AMD's [FidelityFX SDK](https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK) in `pc/upscale/ffx/`, Copyright (C) 2026 Advanced Micro Devices, Inc. | GPL-3.0-or-later; MIT (the headers) |
| QSSR (this repo; Sony's library is the player's own copy and isn't included), after **JohninNL**'s work, no code copied: how the library is called in `pc/upscale/qssr/qssr.c`, with its limits in `core/qssr_ask.h` (the QSSR manual's `MFSR2B_API_CONTRACT.md` and `FUNCTION_REFERENCE.md`, and PS5_QSSRProbe's `examples/qssrprobe/qssrprobe.cpp`); how its commands reach the graphics chip beside the Vulkan driver, and the check for a PS5 Pro, in `pc/upscale/qssr/qssr_os.h` (`qssrprobe.cpp`; the manual's `HARDWARE_AND_FIRMWARE_GATING.md`); how the driver's scratch memory registers are put back, in `qssr.c` ([Project Hyrule: Time Edition](https://github.com/JohninNL1/Project-Hyrule-Time-Edition), `gpu/vk/qssr_stream.cpp`); a real PS5's pictures and command counts in `tests/qssr/console.c` and `tests/qssr/test_qssr.c` (PS5_QSSRProbe's `README.md`) | PS5_QSSRProbe: MIT; Project Hyrule: Time Edition: GPL-3.0 |
| QSSR's lighter settings (this repo), after [qssr-bridge](https://github.com/mtp-24/qssr-bridge) by **mtp**, no code copied: the smaller network in `pc/upscale/qssr/qssr.c`, `core/qssr_ask.h` and "QSSR work" in `core/vrset.h` (its `core/qssr_sizes.h` and `agent/qssr.c`), and what it saves in `core/qssr_ask.h` and `tests/qssr/test_qssr.c` (`docs/FF7-REBIRTH.md`) | GPL-3.0 |
| Wine modules rebuilt with Ghost VR's patches (`wineserver.prx`, `ntdll.prx`, `ntdll.dll`, `winebus.prx`, `wineps5.prx`; in `data/kit/runtime-fix.zip`): prospero-win d9c00be's own Wine 490f6d5 build plus the patches in `pc/wineserver/`, `pc/wine-kit/`, `pc/winebus/` and `pc/wineps5/`. `ntdll.prx` and `wineserver.prx` for kit 0.48 are built by `pc/ntdll/build.sh` | LGPL-2.1-or-later |
| `winedmo.dll` (this repo, `pc/winedmo/`, in `data/kit/runtime-fix.zip`): Wine 490f6d5's `dlls/winedmo` with Ghost VR's changes (it decodes as it demuxes), statically linked with [FFmpeg](https://ffmpeg.org) 7.1.1 built without its GPL parts (`pc/winedmo/ffmpeg-configure.sh`) | LGPL-2.1-or-later |
| `mfsrcsnk.dll`, `mfmp4srcsnk.dll`, `mfasfsrcsnk.dll` (this repo, `pc/winedmo/srcsnk/`, in `data/kit/runtime-fix.zip`): Wine 490f6d5's `dlls/mfsrcsnk`, `dlls/mfmp4srcsnk` and `dlls/mfasfsrcsnk` with one change of Ghost VR's (a read names the stream that waits) | LGPL-2.1-or-later |
| OpenXR loader 1.1.65 (The Khronos Group), `openxr_loader.dll` | Apache-2.0 |
| OpenXR headers (The Khronos Group), `pc/ps5xr/third_party/openxr/include` | Apache-2.0 |
| RE7 VR Reloaded 1.0.3 (`pc/games/re7/reloaded`), the Resident Evil 7 add-on, with its scripts changed by Ghost VR to cost the game less time | as its author released it, no licence stated |

AI upscaling downloads the rest on the player's console, from their makers' own releases, and Ghost VR ships none of it:
[OptiScaler](https://github.com/optiscaler/OptiScaler) 0.9.5 (GPL-3.0), with AMD's FSR 3.1 in its package, and
[bc250-fsr4-fork](https://github.com/daniel-h-0/bc250-fsr4-fork) 4.0.0-rc12 (MIT). NVIDIA's DLSS files are never downloaded or
shipped: a player can use their own.

## Stream to headset

The PC runtime's `wineopenxr.prx` (in `data/kit/runtime-fix.zip` in the app), the capture helper
`gv-capture.elf` (in the same zip) and the headset app `GhostVR-Wireless-26.9-gv1.apk`. Their source is
`remote/` in this repository: the server and backend, the helper, and the patch series
`remote/patches/wivrn/` that the headset app is built from (`remote/tools/build_apk.sh`).

| Component | Where | License |
| --- | --- | --- |
| [WiVRn](https://github.com/WiVRn/WiVRn) v26.9 by Guillaume Meunier, Patrick Nicolas and WiVRn contributors: its `common/` and server pieces, with `remote/patches/wivrn/` | `wineopenxr.prx` | GPL-3.0 |
| WiVRn's `external/`: `magic_enum.hpp` (Daniil Goncharov), `mdns.h` (Mattias Jansson), `inplace_vector.hpp` (Beman Project) | `wineopenxr.prx` | MIT; Unlicense; Apache-2.0 WITH LLVM-exception |
| [Monado](https://gitlab.freedesktop.org/monado/monado) commit f037264d, math helpers from `src/xrt/auxiliary/math` | `wineopenxr.prx` | BSL-1.0 |
| [Eigen](https://eigen.tuxfamily.org) 3.4.0 headers | `wineopenxr.prx` | MPL-2.0 |
| [Boost.PFR](https://github.com/boostorg/pfr) from Boost 1.89.0 | `wineopenxr.prx` | BSL-1.0 |
| [OpenSSL](https://www.openssl.org) 3.5.2 `libcrypto`, static | `wineopenxr.prx` | Apache-2.0 |
| LLVM's libc++ and libc++abi from the PS5 payload SDK, static | `wineopenxr.prx` | Apache-2.0 WITH LLVM-exception |
| Ghost VR Wireless: the WiVRn v26.9 headset app with `remote/patches/wivrn/` (one side-by-side picture, Ghost VR's name and icon), and what WiVRn's build bundles into it: Boost 1.89.0 (BSL-1.0), OpenXR loader 1.1.58 (Apache-2.0), KTX-Software (Apache-2.0), simdjson 4.2.2 (Apache-2.0 or MIT), fastgltf 0.9.0 (MIT), GLM 1.0.2 (MIT), spdlog 1.16.0 (MIT), stb (MIT or public domain), Dear ImGui 1.92.9 (MIT), ImPlot 1.0 (MIT), uni-algo 1.2.0 (MIT or Unlicense), EnTT 4.0.0 (MIT), SPIRV-Reflect (Apache-2.0), Monado (BSL-1.0), OpenSSL 3.6.0 `libcrypto.so` and `libssl.so` (Apache-2.0), curl 8.17.0 (curl), FreeType 2.14.1 (used under GPL-2.0-or-later), HarfBuzz 12.2.0 (MIT), Font Awesome 7 (OFL-1.1) | the `.apk` | GPL-3.0; each bundled component under its own licence |

## Stream from PC

The "Ghost VR Stream from PC" title, PPSA99492 (`data/kit/sfpc.zip` in the app, installed to
`/data/homebrew/PPSA99492` the first time it's used). Its source is `remote/client/` in this repository
with the patches in `remote/patches/wivrn/client.series` and `remote/patches/wivrn-client/`
(`remote/client/build_ps5.sh`).

| Component | License |
| --- | --- |
| [WiVRn](https://github.com/WiVRn/WiVRn) v26.9 headset app by Guillaume Meunier, Patrick Nicolas and WiVRn contributors, with the patches above, and what WiVRn's build bundles into it: Boost 1.89.0 (BSL-1.0), KTX-Software (Apache-2.0), simdjson 4.2.2 (Apache-2.0 or MIT), fastgltf 0.9.0 (MIT), GLM 1.0.2 (MIT), spdlog 1.16.0 (MIT), stb (MIT or public domain), Dear ImGui 1.92.9 (MIT), ImPlot 1.0 (MIT), uni-algo 1.2.0 (MIT or Unlicense), EnTT 4.0.0 (MIT), SPIRV-Reflect (Apache-2.0), OpenXR loader 1.1.58 (Apache-2.0), WebXR input profiles 1.0.20 (MIT), Font Awesome 7 (OFL-1.1), and WiVRn's `external/` as listed under Stream to headset | GPL-3.0; each bundled component under its own licence |
| PS5XR and Ghost VR's PS5 pieces (this repo: `pc/ps5xr/`, `core/`, `remote/client/`), static | GPL-3.0-or-later |
| The Videodec2 decoder (`remote/client/ps5/gv_vdec.cpp`), after [EVO Player](https://github.com/sainsaji/EVO-PLAYER-PS5) by sainsaji | GPL-3.0 |
| [PS5_Vulkan](https://github.com/mihawk-99/PS5_Vulkan) by mihawk-99: RADV from [Mesa](https://mesa3d.org), static | GPL-3.0; MIT (Mesa) |
| The [PS5_PayloadSDK](https://github.com/mihawk-99/PS5_PayloadSDK) platform layer by mihawk-99, after the [PS5 payload SDK](https://github.com/ps5-payload-dev/sdk) (John Törnblom), with LLVM's libc++ and libc++abi, static | GPL-3.0; Apache-2.0 WITH LLVM-exception |
| From the payload SDK's sysroot, static: curl (curl), libpsl (MIT), OpenSSL 3 `libssl` and `libcrypto` (Apache-2.0), HarfBuzz (MIT), FreeType (used under GPL-2.0-or-later), libpng 1.6.43 (libpng-2.0), bzip2 1.0.8 (bzip2-1.0.6), zstd (BSD-3-Clause), GNU libiconv (LGPL-2.1-or-later) | as listed |
| [Inter](https://github.com/rsms/inter) font by The Inter Project Authors, `share/fonts` | OFL-1.1 |
| `gv-sfpc-helper.elf` (this repo, `remote/client/ps5/gv_sfpc_helper.c`) | GPL-3.0 |
| prospero-win's `libc.prx` from Playden's runtime kit 0.21, `sce_module/libc.prx` | as in that kit |

## Quest games (`venture-0251-*.zip`)

Downloaded by the app the first time a Quest game needs it.

| Component | License |
| --- | --- |
| [Venture](https://github.com/Villagers654/Venture) 0.2.5.1 by Villagers654, its Windows package as released without its launcher (`venture.exe`, `WebView2Loader.dll`); `venture-runtime.exe` patched by `quest/venture_patch.py`. The components it bundles keep the licence files it ships, and its own `licenses/THIRD_PARTY_NOTICES.md` | GPL-3.0; each bundled component as in Venture's notices |
| `ghostvr_jitmap.dll` (this repo, `quest/jitmap/`), loaded by `venture-runtime.exe` | GPL-3.0-or-later |
| `java/ghostvr-quest.jar` (this repo, `quest/java/`): Venture's `ApkCache.java` changed to run its steps in-process, with Ghost VR's own classes | GPL-3.0 |
| The Android classes added to `venture-framework.jar` (this repo, `quest/android/`), made from the public API signature files of the [Android Open Source Project](https://android.googlesource.com/platform/prebuilts/sdk) | Apache-2.0 (the API files), GPL-3.0-or-later (the code) |

## Astro Bot's DualSense (`tgovr-mods-astrobot-dualsense.zip`)

The DualSense models are made from "[Playstation 5 Dualsense](https://sketchfab.com/models/878c1f882808477ab81c2fe86d5a3936)"
by AHarmlessPotato and "[DualSense](https://sketchfab.com/models/42a8cf0910324e93a7e3debeb19ce293)" by johnwilliam, both
[CC BY 4.0](https://creativecommons.org/licenses/by/4.0/). Changes: split into ASTRO BOT Rescue Mission's controller
parts, re-meshed, recoloured and placed on the game's joints. The tutorial videos are the game's own with the
controller in them redrawn as the DualSense; the app downloads the set only when you turn it on for your own copy
of the game. `CREDITS.txt` in the zip says the same.

## Installed with games

| Component | License |
| --- | --- |
| [OpenComposite](https://gitlab.com/znixian/OpenOVR) by ZNix and contributors, commit cff07db with `pc/opencomposite/patches/`; carries OpenVR's headers (BSD-3-Clause, Valve), inih (BSD-3-Clause), debugbreak (BSD-2-Clause), the OpenXR loader (Apache-2.0), jsoncpp (public domain or MIT), GLM (MIT) and Microsoft's `d3dx12.h` (MIT) | GPL-3.0 |
| `MFReadWrite.dll` (`pc/nullmedia/`), static [FFmpeg](https://ffmpeg.org) 7.1.1 configured by `pc/nullmedia/ffmpeg-configure.sh` (no GPL or non-free parts); rebuild it with your own FFmpeg with `pc/nullmedia/build.sh` | LGPL-2.1-or-later |

REFramework, UEVR, UEVR profiles, BepInEx, MelonLoader, UE4SS, Unity Mod Manager and community VR mods, VIVR among them,
are never included. The app downloads them from their makers' own releases on your console when you install a game or a
mod, and each game's page names the mod and its maker. Mods from Nexus Mods come from Nexus Mods to your console with
your own account; nothing of Nexus Mods' is copied into the app or onto our server.

## Tests

| Component | Where | License |
| --- | --- | --- |
| `vr_enable.c` and `vivr_dir.h` from [VIVR](https://github.com/thenayr/vivr) by thenayr, tag vr-v0.2.4, unchanged; built for the Mac in the Install VR simulation only | `tests/app/vivr/` | GPL-3.0-or-later |
