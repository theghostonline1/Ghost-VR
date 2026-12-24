# Quest games, checked off the console

What a Quest game does in a Ghost VR tile, on a Linux PC: the Windows Venture package a tile starts, on Wine, with a
mock headset and software Vulkan. No console and no headset. Used for Venture updates and for a report that says a
Quest game went back to Home.

1. `quest/build_venture.sh` builds the package. `ANDROID_JAR=<sdk>/platforms/android-32/android.jar` also checks every
   class `android/FillAndroid.java` adds against Android's own.
2. The mock headset is Venture's `tests/mock_openxr_runtime` built as `venture_mock_openxr_runtime.dll` with
   `mock_openxr_runtime.json` beside it (mingw-w64 g++ 13, `-std=c++23`; `-iquote` for its folder, its d3d11.h hides the
   system's otherwise).
3. `probe/build.sh SDK HELLO_XR_VULKAN.apk OUT.apk` builds the test app: an activity that registers a camera listener
   (what stopped The Thrill of the Fight 2) and uses other Android classes Venture has none of, then Khronos's hello_xr.
   Its log lines start with `probe:`.
4. `MOCK=<folder of 2> AAPT2=<aapt2> probe/run.sh PACKAGE APK OUTDIR [SECONDS]` runs any APK. `OUTDIR` gets `venture.log`,
   `wine.log`, `result.txt` and `frames/`, what each eye was given. `OBB="a.obb b.obb"` adds expansion files.
   `LIMIT=1` gives the program a console tile's address space (`limit.c`, use a copy of the package).

What it can't show: speed, the PS5's own driver, the prospero-win Wine (kit012) and Meta's servers.
A first start turns the app's Java into classes, which takes minutes here when several run together; a second is quick.

On a Mac with Wine 11 (Rosetta, MoltenVK) the same package runs too: `run_mac.sh`, with the mock headset built by
Homebrew's mingw-w64 from Venture's `tests/mock_openxr_runtime` (its DLL links runtime, d3d11, input_timeline, hands,
xr_native, capture and environment). `EXTERNAL=<folder>` shows folders to the app the way the app does for a player's
(`data/queststorage.js`); the probe's `storage` lines say what Java and ARM code found there (12-19: nothing without it,
everything with it, report 647). `BUILD_TOOLS=35.0.0 PLATFORM=android-34 bash build.sh ...` builds with newer tools.
`LIMIT=1` is for the box only: every Wine process on this Mac (Apple M2, Rosetta, MoltenVK) has a macOS `Guard` region at
0xfc0000000-0x7000000000 (63-448 GiB, `vmmap`), so a fixed reservation there fails with error 487 though Wine lists it as
free. Venture 0.3.x's guest heap (0x2000000000) and low arena (192-512 GiB) therefore land at 15 and 16 TiB on the Mac;
on the console and the box they fit below 512 GiB (round 20261224-0849).
