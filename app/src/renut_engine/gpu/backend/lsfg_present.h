#pragma once
// prototype-nx (2026-12-05, the user: "add LSFG and Renut's menu with an option to turn it off", with colosia-nx's
// settings: the performance network, flow 1/4): frame generation at the present (lsfg_present.cpp).
#include <cstdint>
#include <deko3d.h>

namespace plume {
struct Deko3DSwapChain;
}

namespace renut::gpu::lsfg_present {
// Render thread, before a present: 1 when this present goes through frame generation (prototype_lsfg_mode on and Renut's
// menu closed), else 0.
uint32_t Planned(bool unused, uint32_t swap_images);
// The present thread has presented since the last Drain (Renut must not acquire a swap image until Drain).
bool Active();
// Render thread, before Renut acquires a swap image itself or rebuilds the swap chain: every job presented, the present
// queue idle, the swap interval 1 again.
void Drain();
// The thread that owns Renut's queue, after the frame's submit: Renut's picture in 'real' (the swap chain's size and
// format) through the generator to the present thread (colosia-nx's presentation).
// GTAVSWITCH360 (2026-12-24, gtav_frame_motion): 'own': LSFG's chain does not run; 'images' are already drawn, each shown
// for one refresh, in order, then the real frame when 'real'.
constexpr uint32_t kMaxGenerated = 2;
struct Generated {
  bool own = false, real = true;
  uint32_t count = 0;
  const DkImage *images[kMaxGenerated] = {};
};
void SubmitFrame(plume::Deko3DSwapChain *swap, const DkImage &real, const Generated &generated);
// Frames handed over that the present thread is not done with.
uint32_t Waiting();
// GTAVSWITCH360 (2026-12-16): the images really presented over the last second, real and all (real + generated), for
// the FPS overlay. false while LSFG has presented nothing for 2 s.
bool OverlayFps(float &real, float &shown);
}  // namespace renut::gpu::lsfg_present
