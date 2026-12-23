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
