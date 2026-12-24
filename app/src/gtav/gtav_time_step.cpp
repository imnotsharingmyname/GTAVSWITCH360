// GTAVSWITCH360 (2026-12-24): the game's time step without the processor's jitter. EXPERIMENTAL: not run on a console yet.
//
// After LARecomp's frame pacing (github.com/mzzvxm/larecomp, GPL-3.0-only with section 7 terms, Copyright the LARecomp
// authors; src/mc_engine/hooks/frame_pacing.cpp), which found why a RAGE game jumps above 30 fps: frame k is on the
// screen for about as long as update k took, but it was simulated with the time update k-1 took. It plans when each frame
// reaches the screen, holds the picture back until then and simulates that interval. Holding pictures back costs delay,
// and frames where the console is already at its limit, so this takes only the other half: pictures come out at the
// steady rate of the slowest stage while the updates start unevenly, and the step follows that rate. What a step leaves
// out or adds goes into the next ones, so the game's clock keeps real time.
//
// The game's clock (sub_8352BEC8) takes the time base since the stamp at 83DDDF90: the stamp is moved, nothing else.

#include "gtav_script_call.h"

#include <rex/chrono/clock.h>
#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/ppc.h>

#include <algorithm>
#include <cmath>
#include <cstdint>

REXCVAR_DEFINE_BOOL(gtav_even_steps, true, "GTAV",
                    "EXPERIMENTAL. The game moves by the frames' steady rate instead of by the time the last update took, "
                    "and keeps real time over a few frames. false: the last update's time, as the console did");

REX_EXTERN(__imp__sub_8352BEC8);

REX_HOOK_RAW(sub_8352BEC8) {
  constexpr uint32_t kStamp = 0x83DDDF90;
  constexpr double kSeconds = 2.0050125115744777e-08;  // the game's own factor, the console's 49.875 MHz
  static double average = 0, owed = 0, moved = 0;
  static uint32_t frames = 0;
  const uint64_t last = uint64_t(gtav::script::Load32(base, kStamp)) << 32 | gtav::script::Load32(base, kStamp + 4);
  const uint64_t now = rex::chrono::Clock::QueryGuestTickCount();
  const double dt = double(int64_t(now - last)) * kSeconds;
  if (!REXCVAR_GET(gtav_even_steps) || !(dt > 0.004 && dt < 0.060)) {  // a load, a hitch, a second call: its own time
    // What is owed still goes in, so that switching this off or a hitch loses nothing.
    if (dt > 0 && std::fabs(owed) > 1e-7 && dt + owed > 0.001) {
      const uint64_t stamp = uint64_t(int64_t(last) - int64_t(owed / kSeconds));
      gtav::script::Store32(base, kStamp, uint32_t(stamp >> 32));
      gtav::script::Store32(base, kStamp + 4, uint32_t(stamp));
      owed = 0;
    }
    average = 0;
    return __imp__sub_8352BEC8(ctx, base);
  }
  average = average > 0 ? average + (dt - average) * 0.12 : dt;
  owed += dt;
  // The rate, and a tenth of what the clock is behind or ahead by; never far from the real frame.
  const double step = std::clamp(average + (owed - average) * 0.1, dt * 0.5, dt * 1.6);
  owed -= step;
  moved += std::fabs(step - dt);
  const uint64_t stamp = uint64_t(int64_t(now) - int64_t(step / kSeconds));
  gtav::script::Store32(base, kStamp, uint32_t(stamp >> 32));
  gtav::script::Store32(base, kStamp + 4, uint32_t(stamp));
  if (++frames == 3000) {
    REXLOG_INFO("[even steps] 3000 frames: a step differs from its update's time by {:.2f} ms on average; {:.2f} ms owed now",
                moved / 3000.0 * 1000.0, owed * 1000.0);
    frames = 0, moved = 0;
  }
  __imp__sub_8352BEC8(ctx, base);
}
