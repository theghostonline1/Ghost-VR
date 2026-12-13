# winedmo.dll on FFmpeg, one PE module

prospero-win's kits ship Wine's `winedmo.dll` without its Unix half (`winedmo.so`, FFmpeg), and Wine's media
sources otherwise go to GStreamer, which the console doesn't have either. So no Media Foundation movie played:
Unity's WindowsVideoMedia and Unreal's WmfMedia failed with `0xc00d36c4 ... Unsupported bytestream type`
(Space Channel 5 VR froze on its tutorial video, /gvr 444 and 456).

- `src/`: Wine 490f6d5's `dlls/winedmo` (LGPL-2.1). Our changes are under `WINEDMO_PE`: the demuxer also decodes
  (RGB32 video, 16-bit PCM audio), so the media source needs no decoder MFT. `pe_unixlib.c` replaces Wine's
  `unixlib.c`: the "Unix" calls are calls in the same DLL and the game's byte stream is read directly.
- `shim/`: the few Wine-internal headers the sources use.
- `ffmpeg-configure.sh`: the static mingw FFmpeg it links (refs/ffmpeg/install-mingw-dmo).
- `build.sh`: builds `out/winedmo.dll`, marked a Wine builtin; `pc/vrtitle/stage.py` lays it over the runtime.

The tile shell (patch 0005) sets `HKCU\Software\Wine\MediaFoundation\DisableGstByteStreamHandler = 1` in every
prefix so Wine's media sources use it. Test: `tests/winedmo/run.sh` (the Mac's Wine 11, whose own winedmo can't
load its Unix side either).
