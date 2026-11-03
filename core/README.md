# core/: what both tracks share

One copy of everything the PS4 track (ps4/, inside a PS4 process) and the PC track
(pc/, PS5XR inside a prospero-win title) both need. PLAN.md section 6 lists what moves
here: Hmd2 submit and pacing, tracking, input, haptics, the compositor's layer model,
firmware tables, telemetry.

Rules:
- Freestanding C11: only `<stdint.h>`, `<stddef.h>`, `<stdbool.h>`. The PS4 agent has no
  libc. Anything platform-specific comes in through a function table the caller fills.
- No title names, no per-title branches.
- Every file builds for the host too, and has a test in ../tests/.

Files:
- `gvr_stats.h/.c`: the one stats line both tracks log every 10 s (PLAN S6).
