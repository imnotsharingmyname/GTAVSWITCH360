# GTAVSWITCH360 — progress

Measured on one Switch Lite (Atmosphère, emuMMC; sys-clk at CPU 1785 MHz, GPU 921 MHz, memory 1600 MHz for this
title), handheld, launched from the HOME menu icon. Figures come from the game's own log (`log_level = "info"`,
10-second windows). Nothing below is an estimate.


## 2026-12-23, evening: the console's profile finally used (EXPERIMENTAL, not run on a console)

- GCC finds a private function's profile by a CRC of its source path, so a checkout outside `/Users/lolrd/work/gtav/port`
  compiled all 2055 hot copies and most of the renderer (624 functions of `draw.cpp`, `FastDrawLocked` among them)
  without theirs, silently. The build the player ran was such a one. Checked per file with `-Wmissing-profile`: `draw.cpp`
  624 -> 4 missing, shard 0's copies 94 of 175 (after the paths) -> 0. How much faster it runs is NOT known yet. 541 of the copies have counts of zero in the
  recording though the console's samples show some busy (28 % of all samples: `sub_831F2ED8` and other audio code first):
  those compile as before. A new recording would cover them.
- `tools/pgo_paths.py links` makes two links with the recorded paths' CRC to build through (`app/out/switch-pgo`; the
  shell must stand in the link, not `ninja -C`), `shards` writes `app/config/hot_shards.txt`: only 599 of the copies were
  in the shard they were recorded in, as the generator spreads them by file size.
- Four renderer functions changed since the recording and stay without it (ResolveTargetsLockedImpl,
  UploadVertexFetchData, NoteFetchResolveLocked, one log call); DrawStateLockedInner got its back (the camera probe is
  out: it had shown that c0-c11 are world, world-view and world-view-projection).
- Modes (`frame_cap`, the menu's Frame rate): "Auto" is Performance (55), "Balanced" 40, "Battery" 30 with the detail
  easing down in heavy scenes. `gtav_auto_detail` is off otherwise.
- Frame generation (30 fps only) rests while the game cannot make 30 real frames (`gtav_lsfg_needs_30`).
- `[minute]` lines: real fps, 1 % low, limiter time, mode, battery.

## 2026-12-23: real frame rates above 30, frame generation, profile data (none of it has run on a console yet)

- First words from the console (the user, same day; logs not read yet): over 40 real fps with the rate unlocked, and it
  feels better than 30 doubled, which "feels like 30 or less". So "Auto" no longer uses frame generation
  (`gtav_auto_frame_gen = true` brings it back); this change has not run on a console yet.
- `frame_cap`: numbers above 30 now work (the game's own limiter held every setting to 30). "Auto" (new): up to 55 real
  fps, and the usual GPU budget for the resolution where the processor holds it under 33. 56-64 and "Off" run at 55: at 60 the vehicles
  accelerate about 50 % too fast (`gtav_vehicle_safe_cap`). `app/src/gtav/gtav_high_fps.cpp`.
- Script timers keep the fraction of a millisecond (`gtav_script_timer_carry`), as in the old port. The hook needs its
  caller to go through `sub_835243F0`: run `tools/post_codegen.py`; `tools/hook_bypass_check.py` must say 0 bypassed.
- `gtav_auto_bench_s` / `gtav_auto_bench_start_s`: compares 30 + frame generation, 30 and 55 within one session; the
  `[bench]` lines, also printed by `tools/session_report.py`.
- Frame generation records its commands once per phase (`gtav_lsfg_cached_commands`), and starts again after a gap in the
  frames (the check compared a capped value, so it never did).
- 65 files (the kernel calls among them) were compiled without their profile in any checkout but the original one: the
  build now maps the names (`app/CMakeLists.txt`, `pgo-here`).
- The lost command memory in deko3d (about 28 MB a minute): fixed and present in the linked program; a long session has
  yet to confirm it.
- FSR 4: `docs/fsr4-in-gtav.md`.
- Hot functions by the profile's counts: the first is 1.8 % and the first 40 together 17 %, so no few functions can be
  rewritten for a large gain; the sampled profile of the next session (`switch_profile_window_s`) will show waits too.

### The console's session of 2026-12-23, 17:28 (29 minutes, CPU 1785, GPU 460.8, memory 2133 MHz, no crash)

- About 10 of the 29 minutes stood idle at 55 fps; the play itself ran at 24-35 fps with 325-349 % of four cores busy.
- The heap stayed at 1877-1898 MB from minute 8 to the end: the lost command memory (28 MB a minute before) is gone.
- GPU 28-31 ms a frame in most outdoor scenes at 432 lines, the lowest step: at 460.8 MHz the GPU limits too.
- Unlocked: 36.8 fps under 1800 draws a frame, 34.3 up to 2600, 25.4 above. Heavy windows, CPU ms a frame: main thread
  22.8, render thread 22.8, the game's jobs 20.5 + 13.3 + 9.0 + 7.6 + 6.0.
- FSR 4.1.2 Lite, exact, the lite model to 1024x576: 33.75 ms at 460.8 MHz (the app was closed before the packed ones).
- The CPU samples fell in the idle time; the next session takes them early.
- New, not run on a console: `gtav_auto_detail` (draw distance, shadow reach and traffic ease down only while a scene is
  too heavy), battery lines (`[power]`), and a comparison of the player's detail with the lightest.

## Done

| Milestone | State |
| --- | --- |
| Baseline build of upstream gtav-nx 0.1.0 (macOS workflow, TU27) | Built and played on the console |
| HOME menu icon (forwarder NSP, cores 0-3) | Works; name, publisher and icon from the player's own disc art |
| LSFG frame generation (blacklight_reswitch port, 30 x2) | Works on the console |
| Real / shown FPS counter | Built; shows on the console |
| Dynamic resolution and FSR 1 sharpening tuned for frame generation | In the defaults; see below |
| macOS converter app (game files + Lossless.dll + prod.keys → SD folder) | Built; see docs/converter.md |

## Frame generation, Switch Lite

| Run | Settings | Real fps (10 s windows) | Shown | Notes |
| --- | --- | --- | --- | --- |
| 1 | LSFG on, dynamic resolution up to 720, GPU budget 34.5 ms | 26-30 | 52-60 | GPU 33 ms a frame in play: LSFG had no room |
| 2 | GPU budget 26 ms | 21.7-28.9 | 43-58 | The CPU-aware budget raised itself; resolution stayed high |
| 3 | Density 40 %, draw distance and shadow reach 0.65, cap 648 lines | 23.7-30.0, mostly 29-30 | 47-60 | Dynamic resolution swung 468 ↔ 648 lines every 5-20 s |

Findings:

- On the 60 Hz panel only 30 x2 is evenly paced. The 25 / 20 holds round to 30 on the refresh grid
  (`display_sync::NextRelease`), and 50 or 40 shown cannot be even on 60 Hz anyway.
- Run 3's drops came from dynamic resolution stepping back up: the CPU-aware budget rose to 31-38 ms and took the 3D
  image to 612-648 lines, where the GPU needed 30-33 ms. The defaults now use a fixed 26 ms budget
  (`sasrt_dynamic_cpu_aware = false`) and step up only after 6 s with 2.5 ms to spare. **Not yet measured on the
  console.**
- Even at a full 30 / 60, generated frames are presented about 11-13 ms after a real one and real ones 22-24 ms after a
  generated one (`[lsfg pace]`), not 16.7 / 16.7. To look at next.

## Next

1. Measure the fixed-budget defaults on the console.
2. Even out LSFG's present spacing at 30 x2.
3. SwitchWarp stage 1: late input and rotation-only camera reprojection, compared with LSFG on the console.
4. Rebrand the remaining user-facing names (the NRO and its folder stay `gtav-nx` for existing installs).
