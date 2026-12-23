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
