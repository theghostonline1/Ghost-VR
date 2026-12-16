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
