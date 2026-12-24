#pragma once
// GTAVSWITCH360 (2026-12-24): the 3D picture enlarged with the frames before it (gtav_picture 4 and 5). temporal.cpp.

#include <cstdint>

#include <plume_render_interface.h>

namespace renut::gpu {
struct HostSurface;
namespace temporal {

extern bool g_on;       // the camera is read this frame: for the enlarging, the frame generation or both
extern bool g_enlarge;  // gtav_temporal, this frame

// Once a frame, where the frame's scales are latched.
void NewFrameLocked();
// The viewport of a draw, shifted by the frame's part of a pixel when it draws the scene through the game's camera.
// part: the target's width against the whole picture's 1280 (640x360 buffers of the same view: 0.5).
// c0, c4, c8, c12: the vertex shader's constants there, four big-endian registers each (RAGE's world, world-view,
// world-view-projection and inverse view matrices).
void ShiftLocked(plume::RenderViewport &viewport, HostSurface *depth, uint32_t full_width, uint32_t full_height,
                 float part, const float depth_remap[2], uint32_t vertices, const uint8_t *c0, const uint8_t *c4, const uint8_t *c8,
                 const uint8_t *c12);
// The scene ('source_slot', width x height) into 'target' (out_width x out_height, 'format') through the history. The
// history's slot now, to be sharpened from, or kInvalidDescriptor: nothing drawn. Leaves its own state bound.
uint32_t ResolveLocked(uint32_t source_slot, uint32_t width, uint32_t height, uint32_t out_width, uint32_t out_height);
// Once the 3D is done: the camera's motion since the last frame, when the next present generates a frame from it. true:
// drawn, its own state left bound.
bool MotionLocked();
// For the frames presented from now on: whether they go through GenerateLocked.
void WantMotionLocked(bool wanted);
bool DynamicOn();  // gtav_picture 4 and 5: the 3D's lines follow the GPU's time (surfaces.cpp)
bool FrameMotionOn();  // gtav_frame_motion
// Once a finished picture ('current_slot', width x height), before GenerateLocked: what moved since the last one, the
// camera's motion and the objects'. 'follows': the last call's picture is the one before this. false: not known (a cut, a
// menu, the first picture), so nothing is to be generated.
bool PrepareLocked(uint32_t current_slot, uint32_t width, uint32_t height, bool follows);
// The picture at 'when' (0 the last, 1 the current) between two finished ones of this size, into 'target'. false: not
// drawn.
bool GenerateLocked(uint32_t current_slot, uint32_t last_slot, float when, const plume::RenderFramebuffer *target,
                    uint32_t width, uint32_t height, plume::RenderFormat format);
void ForgetTargetLocked(const HostSurface *surface);

}  // namespace temporal
}  // namespace renut::gpu
