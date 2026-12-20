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

- `srcsnk/`: Wine's media sources (`mfmp4srcsnk.dll`, `mfasfsrcsnk.dll`, `mfsrcsnk.dll`; the same three in every kit),
  with one change: a read names the stream that waits (`WINEDMO_WANT` in `src/wine/winedmo.h`). Wine's own read the file
  in its order and queued what nobody had asked for. Those are small packets on a PC, but whole pictures here, as ours
  decodes: a sound track that ends before its picture had the rest of the film decoded into memory, 2.6 GB for 25 s of
  720p (Arcade Paradise VR 653, 614). Now winedmo keeps the other streams' packets packed until they are asked for, and
  each stream ends by itself. `srcsnk/build.sh` builds them; the app lays them over the runtime with `winedmo.dll`.

- `dmo/`: Wine's audio resampler (`resampledmo.dll`) with upstream's 91fabe0d, which prospero-win has since kit 0.47: sound
  that goes from 48 kHz to 48 kHz lost its times, and Unity refused every movie with such sound (0xc00d36c8: Tin Can VR
  624, Vertigo Remastered 566, Blade and Sorcery 591). The kits before 0.47 all have the same file, the old runtime for
  REFramework games another one, which it keeps.

The tile shell (patch 0005) sets `HKCU\Software\Wine\MediaFoundation\DisableGstByteStreamHandler = 1` in every
prefix so Wine's media sources use it. Test: `tests/winedmo/run.sh` (the Mac's Wine 11, whose own winedmo can't
load its Unix side either).
