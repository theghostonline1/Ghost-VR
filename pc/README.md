# pc/: the PC VR track

Windows PC VR games on prospero-win (Wine) with PS VR2 through PS5XR. Merged from the shipped
HLA-PSVR2 1.0.5 and RE7-PSVR2 1.0.7 trees (both histories kept). See ../PLAN.md, track B.

- `ps5xr/runtime/src`: PS5XR, the OpenXR runtime for PS VR2 (one copy for every game).
- `wineopenxr/`: the Windows-to-PS5 OpenXR bridge (PE builtin + unix .prx with PS5XR hosted).
- `opencomposite/`: OpenVR on OpenXR, patch set over OpenComposite cff07db.
- `nullmedia/`: MFReadWrite on FFmpeg (movies in games that use Media Foundation).
- `vrtitle/`: the prospero-win VR title patch and the staging scripts.
- `uevr_loader/`: loads UEVR's backend from inside the game (Wine here can't start its injector).
- `games/<game>/`: per-game data (icon, launch options, profile env, mod files). Every behaviour tweak in here is data for one game.
- `build.sh shell`, `build.sh runtime <name>`, `deps.sh`: the one title shell and the shared Wine runtime; the app makes each game's tile.

`dl/`, `refs/` and `prospero-win-v020/` are made by `deps.sh` (not in git).
