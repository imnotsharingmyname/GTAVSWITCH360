# FSR 4.1.2 Lite in this port: where it stands (2026-12-23)

Not integrated. The upscaler itself is a separate project (FSR4NX); its shaders hold AMD's weights and are not in this repository.

## Why not yet: the cost, measured on the console (GPU read as 1152 MHz)

- FSR4NX 0.3.0, 640x360 to 1280x720, packed FP16 network: 19.67 ms a frame (the exact network: 26.14 ms).
- This game's whole GPU frame with the dynamic resolution at 432 to 648 lines: 21.0 ms on average.

So FSR would add about as much as the whole frame costs now, and a lower render resolution cannot win that back. At its
smallest size (384x216 to 768x432, 7.21 ms) it may fit a 30 fps frame, at a lower output resolution than the game has now.
The CPU, not the GPU, limits the frame rate in the busy scenes, and FSR does nothing for that.

## What is missing on the game's side

| Input | State |
|---|---|
| Colour before the HUD | the renderer has no split between the scene and the HUD that FSR could use yet |
| Depth | rendered; needs a readable copy at that point of the frame |
| Camera jitter | none: the projection (or the viewport) of the scene's draws has to be shifted each frame |
| Motion vectors | none found in the renderer. From depth and the camera matrices for the static world; moving objects need more |
| Exposure | FSR can compute its own |

`gtav_camera_probe = true` logs vertex constants c0-c15 of a few large draws once a minute (`[camera probe]`). They are
believed to be RAGE's world, world-view, world-view-projection and inverse view matrices; jitter and camera motion vectors
depend on that being true. Check a session's log before writing either.

## 2026-12-24: the enlarging over time and the motion-based generated frame (EXPERIMENTAL, not run on a console yet)

FSR 4.1's own network stays out of the game: it took 19.67 ms for a 1280x720 picture at 1152 MHz,
and a 1920x1080 one has 2.25 times the pixels.
In its place, `render/temporal.cpp` takes the same inputs (depth, camera motion, sub-pixel shifts, the kept picture) with a
fixed rule instead of a network. It is not AMD's FSR.

**The camera.** RAGE's vertex shaders carry world (c0-c3), world-view (c4-c7), world-view-projection (c8-c11) and the
inverse view (c12-c15), row vectors. Checked on three recorded samples: inverse(WV) * WVP is a clean 16:9 perspective with
its near plane at 0.5. A draw is the scene's when it covers a whole 16:9 depth target and its c4-c11 are such a pair.

| Setting | What it does |
|---|---|
| `gtav_picture = 4` | 1920x1080 put together over the frames from 3D of `gtav_temporal_height` (540) lines |
| `gtav_picture = 5` | the same at 1280x720 |
| `gtav_frame_motion` | the generated frame made from the camera's motion at full size, instead of LSFG |

All are off by default and are rows of the in-game menu.

Shader sizes (instructions a pixel, counted from the compiled code): temporal 426, FSR 1's EASU 461, RCAS 128, the
generated frame 161, the motion 77 (at 640x360).

Scores against true pictures, on nxup's synthetic test scenes (dB, not the game):

| | Scene 1 | Scene 2 |
|---|---|---|
| Temporal + RCAS, 360 to 720 lines | 24.4 | 34.5 |
| FSR 1, the same | 18.6 | 28.4 |
| Generated frame from the camera's motion | 26.0 | 29.9 (28.7 when a moving car's own motion is not known, as in the game) |
| The last frame shown again | 11.3 | 21.2 |

**Known weakness:** nothing knows the motion of single objects. A car crossing the picture scores below FSR 1 with the
temporal picture (21 against 24 dB), and in a generated frame it stays at one of its two places.

**The log:** `[temporal]` and `[frame motion]` every 1800 frames; the GPU profile's labels are `temporal upscale`,
`frame motion` and `generated frame`.

**For whoever edits `draw.cpp`:** another branch or call in `FastDrawLocked` or `DrawStateLockedInner` changes their shape
and the compiler silently drops their recorded profiles. Compile it with `-Wcoverage-mismatch` without
`-Wno-coverage-mismatch`; only "number of counters" and "control flow" messages matter.

## 2026-12-24, later: the network behind the picture, and the shift that was missing (EXPERIMENTAL, not run on a console yet)

- **The shift reached 5 draws a frame.** The console's log of ba114b49 says "5 draws shifted": `ShiftLocked` asked for a
  viewport at 0,0, and `banjo_renut_half_pixel_offset` puts every scene viewport at half a pixel. Without the shift the
  frames hold the same samples, and nothing can be put together from them. Now up to 0.51 pixels pass.
- **`gtav_temporal_net`** (default true): a trained network (nxup v4) looks at the last picture against the colours here
  now, at half the output's size, and steers four of `ui_temporal_ps.hlsl`'s rules at a quarter of it: `ui_steer_in_ps`,
  `_a_`, `_b_`, `_c_` (written by nxup's `v4/gen_hlsl.py`), then `ui_temporal_net_ps`. It was trained mostly without the
  motion of single objects, as in the game, with things that stay in place on the screen, from 480 to 600 lines to 720.
- **`gtav_upscaler`** (default true): `gtav_picture` 5 without the developer menu, 468 to 720 lines by the GPU's time.
  false: 720 lines always, as before.

Scores of the trained network (nxup v4, a61239f; made-up test scenes, all kinds of motion, against a clean 720p
picture; higher dB and lower flicker are better). "720 now" is the picture the game has shown so far.

| 3D lines | fixed rule | network | 720 now |
|---|---|---|---|
| 505 | 18.61 dB, 18.5 | 19.69 dB, 18.3 | 19.24 dB, 16.1 |
| 540 | 18.93 dB, 18.2 | 20.42 dB, 16.7 | 20.18 dB, 15.0 |
| 610 | 19.11 dB, 17.9 | 20.85 dB, 15.9 | 20.18 dB, 15.4 |
| 685 | 19.94 dB, 15.8 | 21.68 dB, 13.5 | 20.19 dB, 14.2 |
| 720 | 18.64 dB, 18.8 | 20.20 dB, 16.7 | 18.60 dB, 19.0 |

Up to about 610 lines it flickers somewhat more than today's picture. 468 lines was not scored. Neither the time nor
the look has been checked on a console.

CORRECTION (2026-12-24, 23:16): those scores came from small, short clips. On the two wide recorded scenes (360 to 720 lines,
nxup v4/vs_fsr4.py) the same network, s8, is WORSE than the fixed rule: 22.41 against 23.97 dB and 33.87 against 34.83
(AMD's FSR 4: 22.95 and 35.62). Its first output (how loose the colours are held) does the harm. s8 must not be installed;
v4/train5.py trains again on longer, wider clips from 360 to 720 lines.

RESULT (23:35): w8, trained on longer and wider clips, loses to the fixed rule on the recorded scenes too (21.94 / 33.39 dB). At
the game's ratios (v4/game4.py, a still world under a moving camera) the rule has 24.07 dB at 467 lines, 24.75 at 540, 25.22
at 612 and 25.82 at 720; the network 23.67 to 25.78; 720 lines drawn outright, without SMAA, 22.31. The rule flickers a little
more than the outright picture below 720 lines (6.05 against 5.26 at 540). The network wins only where things move by
themselves (23.63 against 22.82 at 540). So `gtav_temporal_net` is off by default and the shipped upscaler is the fixed rule.

## 2026-12-25: console test of 2aa6d81e, and what followed (EXPERIMENTAL, not run on the console yet)

About 85 seconds on battery, the first of them loading. GPU 21.6 to 23.8 ms a frame (27 to 33 before), 29.6 to 40.7 fps by 10
seconds: in the slow ones the GPU was at 21.6 ms, so the CPU holds the frame there. The main thread works about 23 ms of a
33.7 ms frame. 576 to 540 lines saved 1 to 1.7 ms. The picture was found blurry. Two causes:

- textures: fewer lines take smaller mip levels. `gtav_temporal_lod_bias` (-0.3) and the ratio of the lines go into the
  samplers' LOD bias now.
- at 720 lines the shift stayed on, but neither the temporal pass nor RCAS ran. Both run at every size now.

Also: `gtav_temporal_low` (576) is the fewest lines; where the CPU holds the frame, the GPU's time budget grows to 85 % of the
frame; the shader's spread is tighter (see its head); `gtav_thread_home` (2) compares the main thread alone on core 0 with the
threads as before, by turns of 10 s from 90 s after the start, keeps the faster one and logs `[thread home]`.

Main thread, from the console profile of efa62f05 (1613 running samples over 808 functions, the largest 4.7 %): no one slow
function. The largest, sub_8281CCF0, stood on three dependent loads. `app/src/cpu/hot/prefetch_rules.txt` loads them ahead in
sub_82710F08's list walk (at most about 4 % of the thread's work; not measured on the console yet). The rule was put into
app/generated/hot/n_82710F08.h by hand: tools/localize_native.py run bare lacks post_codegen's data and rewrites every copy.

## 2026-12-25, console run of b1b130a0 (battery, about 7 minutes)
27.6 to 31.1 real fps a minute once driving, GPU 23 to 28 ms, 3D at 576 to 612 lines: the main thread (64 to 74 % of a core)
holds the frame. `[thread home]` 32.53 ms against 33.84 ms, but not for what it says: the code ran on the game's render
thread and set the current thread's cores, so the render thread had core 0 and the main thread only the higher priority.
`gtav_thread_home` now sets them by handle and compares three placements: nobody, main thread, render thread. Untested.
