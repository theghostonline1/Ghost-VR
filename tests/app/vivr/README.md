# VIVR's vr-enable for the Mac simulation

`vr_enable.c` and `vivr_dir.h` are VIVR's own files, unchanged, from
[thenayr/vivr](https://github.com/thenayr/vivr) tag `vr-v0.2.4` (commit aafe2ef6), GPL-3.0-or-later:
`native/vr-enable/vr_enable.c` (sha256 e96f4b75...) and `native/vivr_dir.h` (sha256 6141e604...).

`tests/app/test_payloadmods.mjs` copies them to a temporary folder, points their two absolute paths
(`/system_data/priv/mms/appinfo.db` and `/data/vivr/`) under the test's simulated console, and builds them for
the Mac against the system SQLite with `notify_stub.c` in place of the console's notification call. Ghost VR's
Install VR then runs VIVR's real SQL against a stand-in `appinfo.db` through a simulated Payload Manager.

When a VIVR release changes `vr_enable.c`, copy the new one here (and update this note) so the simulation
keeps running what players run.
