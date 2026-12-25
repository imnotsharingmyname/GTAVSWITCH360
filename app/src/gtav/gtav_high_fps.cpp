// GTAVSWITCH360 (2026-12-23): real frame rates above the Xbox 360's 30.
//
// Three things held or broke them, all known from the old port (gtav/src/frame_limit.cpp, script_timer_fix.cpp):
// - The game has a limiter of its own (sub_827B5878: N/60 s a frame, N = the int at 8391D9D4, 2 on the 360), so
//   frame_cap alone never raised the rate. N = 0 while the cap is not 30.
// - Script threads add int(time step * 1000) to TIMERA / TIMERB: short or slowed frames lose the fraction, and "WASTED"
//   (time scale 0.05) stayed forever. The fraction is carried per thread.
// - At 60 Hz pacing the vehicles accelerate about 50 % too fast; 29-55 and 65-120 fps drive like 30 (the old port's
//   drive tests). SafeCap keeps every cap out of 56-64: "60" and "Off" run at 55.
//
// frame_cap "Auto": up to 55 real frames, never generated ones (the user on the console, 2026-12-23: 40 real feels better
// than 30 doubled, which "feels like 30 or less"). A generated frame needs the next real one first, so it adds delay, and
// under 30 real a pair does not fit a whole number of 60 Hz refreshes (17.5 and 27 ms measured). Where the processor
// holds the game under 33 fps the resolution gets the usual GPU budget back. gtav_auto_frame_gen: 30 doubled there.
// "Battery", "Balanced" and "MaxFps" (the menu's Performance) set the clocks only (2026-12-24). Plugged in, the console of 2026-12-23 (GPU 1152 MHz) made
// 36.6 fps with the GPU at 19 ms of 27 and the four cores 85-90 % busy, 47.7 under 1800 draws and 32.5 over 2600.
// The console's session of 2026-12-23 had 13-20 ms of main thread work a frame in its lighter windows, held to 33.3 by
// the limiter, and a median of 38.5 ms in the busy ones.

#include "gtav_high_fps.h"

#include "gtav_clocks.h"
#include "gtav_draw_hold.h"
#include "gtav_settings.h"
#include "renut_engine/perf/frame_stats.h"

#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/platform.h>
#include <rex/ppc.h>

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <unordered_map>
#include <vector>

#if REX_PLATFORM_SWITCH
extern "C" {  // the header alone has no C linkage (switch.h adds it)
#include <switch/services/psm.h>
}
#endif

REXCVAR_DEFINE_BOOL(gtav_vehicle_safe_cap, true, "GTAV",
                    "Frame caps of 56 to 64, and no cap, run at 55: at 60 the game's vehicles accelerate about half as "
                    "fast again as at 30");
REXCVAR_DEFINE_BOOL(gtav_script_timer_carry, true, "GTAV",
                    "Script timers keep the fraction of a millisecond that the game drops each frame (above 30 fps the "
                    "WASTED screen never ended without it)");
REXCVAR_DEFINE_INT32(gtav_high_fps_gpu_us, 17000, "GTAV",
                     "Dynamic resolution's GPU budget in microseconds while the cap is above 30 (0: the usual one)")
    .range(0, 40000);
REXCVAR_DEFINE_BOOL(gtav_gpu_profile_once, true, "GTAV",
                    "Logs the GPU's time by kind of work, then by pixel shader, once for each picture (gtav_picture), after "
                    "20 s of play in it (renut_gpu_profile, banjo_renut_diag_gpu_shaders)");
REXCVAR_DECLARE(int32_t, gtav_picture);
REXCVAR_DECLARE(bool, gtav_frame_motion);
REXCVAR_DECLARE(bool, gtav_temporal);
REXCVAR_DEFINE_INT32(gtav_frame_generation, 0, "GTAV",
                     "Frame generation in any mode. 0 = off, 1 = Lossless Scaling's, 30 real frames a second shown as 60, 2 "
                     "(EXPERIMENTAL) = this port's own, from the camera's and the objects' motion: a picture for each of the "
                     "screen's 60 refreshes from any number of real frames")
    .range(0, 2);
REXCVAR_DEFINE_INT32(gtav_temporal_battery_us, 28000, "GTAV",
                     "gtav_picture 4 and 5: the GPU's time a frame in microseconds that the 3D's lines aim at on battery "
                     "in the modes above 30 fps (28000: 35 fps)")
    .range(8000, 40000);
REXCVAR_DEFINE_INT32(gtav_temporal_charging_us, 18000, "GTAV",
                     "The same while charging (18000: a little over 50 fps)")
    .range(8000, 40000);
REXCVAR_DECLARE(bool, banjo_renut_diag_gpu_shaders);
REXCVAR_DECLARE(double, renut_gpu_profile);
REXCVAR_DEFINE_BOOL(gtav_auto_frame_gen, false, "GTAV",
                    "frame_cap Auto: hold 30 fps with frame generation where the game cannot stay above 33 real fps "
                    "(false: real frames only, as many as it makes)");
REXCVAR_DEFINE_BOOL(gtav_auto_detail, false, "GTAV",
                    "Draw distance, sun shadow reach and traffic go down in steps while a scene is too heavy (under 30 "
                    "fps at a cap of 30, under 38 above it) and come back after it; the settings are the most it uses. "
                    "The Battery mode does so whatever this says");
REXCVAR_DEFINE_INT32(gtav_balanced_fps, 40, "GTAV", "The Balanced mode's frame rate").range(31, 55);
REXCVAR_DEFINE_BOOL(gtav_lsfg_needs_30, true, "GTAV",
                    "Frame generation rests while the game cannot make 30 real fps: a pair then does not fit the 60 Hz "
                    "screen's refreshes (17 and 27 ms measured) and its GPU time slows the real frames further");
REXCVAR_DEFINE_INT32(gtav_auto_bench_s, 0, "GTAV",
                     "Compare up to 55 real fps with the player's detail and with the lightest, and 30 fps with the "
                     "lightest, this many seconds each, twice, from gtav_auto_bench_start_s on; the results go to the log ([bench]). 0: off")
    .range(0, 600);
REXCVAR_DEFINE_INT32(gtav_auto_bench_start_s, 150, "GTAV", "Seconds after the start when the comparison begins")
    .range(0, 7200);

int BlurFrameCapNow();  // katamari_keys.cpp; -3: Auto
namespace renut::gpu::temporal {
bool FrameMotionOn();  // render/temporal.cpp
}

namespace gtav {
std::atomic<int> g_cap_now{0};
std::atomic<bool> g_lsfg_hold_off{false};
std::atomic<int> g_gpu_budget_us{0};
std::atomic<float> g_detail{1.0f};
}  // namespace gtav

namespace {

using Clock = std::chrono::steady_clock;
constexpr uint32_t kFrameIntervalVblanks = 0x8391D9D4;
constexpr int kHigh = 55;

std::atomic<double> g_wait_ms{0};  // renutFrameLimit's, from the thread that presents
double g_game_wait_ms = 0;         // the game's own limiter, on its main thread

uint32_t Load32(const uint8_t* base, uint32_t a) {
  const uint8_t* p = base + a;
  return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3];
}
void Store32(uint8_t* base, uint32_t a, uint32_t v) {
  uint8_t* p = base + a;
  p[0] = uint8_t(v >> 24), p[1] = uint8_t(v >> 16), p[2] = uint8_t(v >> 8), p[3] = uint8_t(v);
}

// cap 0: the player's. fast: the GPU budget for rates above 30.
void Mode(int cap, bool lsfg, bool fast) {
  gtav::g_cap_now.store(cap, std::memory_order_relaxed);
  gtav::g_lsfg_hold_off.store(!lsfg, std::memory_order_relaxed);
  gtav::g_gpu_budget_us.store(fast ? REXCVAR_GET(gtav_high_fps_gpu_us) : 0, std::memory_order_relaxed);
}

// Once for each picture, from 20 s of play in it on: 35 s of the GPU's time by kind of work, then 50 s by pixel shader
// (one frame in eight timed). What to make cheaper next. The timestamps cost a little time, so the log says when.
void ProfileGpu(double frame_ms) {
  static const bool on = REXCVAR_GET(gtav_gpu_profile_once);
  // Not over loads, menus and pauses, where the GPU has next to nothing to draw.
  if (!on || frame_ms >= 250 || renut::frame_stats::Get().gpu_ms < 8.0) return;
  static double played[6] = {};
  static int stage[6] = {};  // 0 not yet, 1 by kind of work, 2 by shader, 3 done
  static int now = -1;
  const int picture = std::clamp(REXCVAR_GET(gtav_picture), 0, 5);
  const auto set = [](double seconds, bool shaders) {
    REXCVAR_SET(banjo_renut_diag_gpu_shaders, shaders);
    REXCVAR_SET(renut_gpu_profile, seconds);
  };
  if (now >= 0 && now != picture) {  // changed in the middle: that picture again later
    if (stage[now] == 1 || stage[now] == 2) {
      set(0.0, false);
      stage[now] = 0, played[now] = 0;
      REXLOG_INFO("[gpu profile] picture {}: stopped, the picture was changed", now);
    }
  }
  now = picture;
  played[picture] += frame_ms;
  const int want = played[picture] < 20000 ? 0 : played[picture] < 55000 ? 1 : played[picture] < 105000 ? 2 : 3;
  if (want == stage[picture]) return;
  stage[picture] = want;
  set(want == 1 ? 15.0 : want == 2 ? 20.0 : 0.0, want == 2);
  REXLOG_INFO("[gpu profile] picture {}: {}", picture, want == 1 ? "by kind of work" : want == 2 ? "by pixel shader" : "done");
}

struct Phase {
  const char* name;
  int cap;
  bool lsfg;
  float detail;
};
constexpr Phase kPhases[] = {{"up to 55 real fps, the player's detail", kHigh, false, 1.0f},
                             {"up to 55 real fps, the lightest detail", kHigh, false, 0.0f},
                             {"30 fps, the lightest detail", 30, false, 0.0f}};
constexpr int kPhaseCount = int(std::size(kPhases)), kRounds = 2;

// The battery's charge in percent, with its fraction; below 0: not known.
double Battery() {
#if REX_PLATFORM_SWITCH
  static const bool ready = R_SUCCEEDED(psmInitialize());
  double percent = 0;
  if (ready && R_SUCCEEDED(psmGetRawBatteryChargePercentage(&percent))) return percent;
#endif
  return -1;
}

bool Charging() {
#if REX_PLATFORM_SWITCH
  static uint32_t frames = 0;
  static bool charging = false;
  if (frames++ % 60 == 0) {
    static const bool ready = R_SUCCEEDED(psmInitialize());
    PsmChargerType type = PsmChargerType_Unconnected;
    charging = ready && R_SUCCEEDED(psmGetChargerType(&type)) && type != PsmChargerType_Unconnected;
  }
  return charging;
#else
  return true;
#endif
}

void Report(int index, std::vector<float>& ms, double waited) {
  if (ms.size() < 60) return;
  double sum = 0;
  for (float v : ms) sum += v;
  std::sort(ms.begin(), ms.end());
  const size_t n = ms.size(), low = std::max<size_t>(1, n / 100);
  double slow = 0;
  for (size_t i = n - low; i < n; ++i) slow += ms[i];
  REXLOG_INFO("[bench] {} (round {}): {} real frames, mean {:.2f} ms = {:.2f} real fps, median {:.2f} ms, 1 % low {:.2f} "
              "fps, longest {:.1f} ms; {:.2f} ms a frame in the limiter",
              kPhases[index % kPhaseCount].name, index / kPhaseCount + 1, n, sum / double(n), 1000.0 * double(n) / sum,
              ms[n / 2], 1000.0 * double(low) / slow, ms.back(), waited / double(n));
  REXLOG_INFO("[bench] battery {:.3f} %", Battery());
}

// True while the comparison runs.
bool Bench(Clock::time_point now, double frame_ms, double wait_ms) {
  static const int seconds = REXCVAR_GET(gtav_auto_bench_s);
  if (seconds <= 0) return false;
  static const Clock::time_point start = now + std::chrono::seconds(REXCVAR_GET(gtav_auto_bench_start_s));
  static int index = -1;
  static std::vector<float> ms;
  static double waited = 0;
  if (now < start || index >= kPhaseCount * kRounds) return false;
  const double at = std::chrono::duration<double>(now - start).count();
  const int want = int(at / seconds);
  if (want != index) {
    if (index >= 0) Report(index, ms, waited);
    index = want;
    ms.clear();
    ms.reserve(size_t(seconds) * 64);
    waited = 0;
    if (index >= kPhaseCount * kRounds) {
      REXLOG_INFO("[bench] finished");
      return false;  // the caller sets the mode
    }
    const Phase& p = kPhases[index % kPhaseCount];
    REXLOG_INFO("[bench] {} (round {}) starts", p.name, index / kPhaseCount + 1);
    Mode(p.cap, p.lsfg, p.cap > 30);
    gtav::g_detail.store(p.detail, std::memory_order_relaxed);
  } else if (at - double(want) * seconds > 3.0) {  // the first seconds settle the resolution
    ms.push_back(float(frame_ms));
    waited += wait_ms;
  }
  return true;
}

// gtav_auto_detail. What the Switch's own large ports do for good (shorter draw distance and shadows, fewer people) only
// where a scene needs it: the console's session of 2026-12-23 made 36.8 fps under 1800 draws and 25.4 over 2600.
void Detail(bool on, Clock::time_point now, int cap, double frame_ms, double wait_ms) {
  static double frame = 25, work = 25;
  static Clock::time_point stepped = now, heavy = now, light = now;
  if (!on) {
    gtav::g_detail.store(1.0f, std::memory_order_relaxed);
    return;
  }
  if (frame_ms >= 250) return;  // a load
  frame += (frame_ms - frame) * 0.05;
  work += (frame_ms - wait_ms - work) * 0.05;
  const bool slow = cap > 0 && cap <= 30;
  if (frame < (slow ? 34.5 : 26.3)) heavy = now;
  if (work > (slow ? 26.0 : 21.0)) light = now;
  const auto since = [&](Clock::time_point t) { return std::chrono::duration<double>(now - t).count(); };
  const float was = gtav::g_detail.load(std::memory_order_relaxed);
  float detail = was;
  if (since(heavy) > 1.5 && since(stepped) > 1.0)
    detail = std::max(0.0f, was - 0.1f);
  else if (since(light) > 5.0 && since(stepped) > 3.0)
    detail = std::min(1.0f, was + 0.1f);
  if (detail == was) return;
  stepped = now;
  gtav::g_detail.store(detail, std::memory_order_relaxed);
}

// Whether frame generation may run at a cap of 30: off after 1.5 s under 29 real fps, on again after 4 s with room for
// its own GPU time (measured by the frame's work without it).
bool PairsFit(Clock::time_point now, double frame_ms, double wait_ms) {
  static const bool on = REXCVAR_GET(gtav_lsfg_needs_30);
  if (!on) return true;
  static bool fits = true;
  static double frame = 33.3, work = 25;
  static Clock::time_point holds = now;
  static double pause = 4;  // doubled when it did not last
  static Clock::time_point changed = now;
  if (frame_ms >= 250) return fits;  // a load
  frame += (frame_ms - frame) * 0.06;
  work += (frame_ms - wait_ms - work) * 0.06;
  const auto since = [&](Clock::time_point t) { return std::chrono::duration<double>(now - t).count(); };
  if (!(fits ? frame > 34.5 : work < 27.0 && frame < 33.8)) holds = now;
  if (since(holds) > (fits ? 1.5 : pause)) {
    if (fits) pause = since(changed) < 20.0 ? std::min(pause * 2, 64.0) : 4.0;
    fits = !fits;
    changed = holds = now;
    static uint32_t lines = 0;
    if (++lines <= 200)
      REXLOG_INFO("[frame generation] {} (a frame {:.1f} ms, its work {:.1f} ms)", fits ? "on" : "rests", frame, work);
  }
  return fits;
}

// One line a minute of frames, without loads (tools/session_report.py leaves out the menus and idle time).
void Played(double frame_ms, double wait_ms, int cap) {
  static std::vector<float> ms;
  static double waited = 0, sum = 0;
  if (frame_ms >= 250) return;
  ms.push_back(float(frame_ms));
  sum += frame_ms, waited += wait_ms;
  if (sum < 60000) return;
  std::vector<float> s = ms;
  std::sort(s.begin(), s.end());
  const size_t n = s.size(), low = std::max<size_t>(1, n / 100);
  double slow = 0;
  for (size_t i = n - low; i < n; ++i) slow += s[i];
  REXLOG_INFO("[minute] cap {}: {:.1f} real fps, 1 % low {:.1f}, median {:.1f} ms, {:.1f} ms a frame in the limiter; "
              "frame generation {}, detail {:.1f}, battery {:.3f} %{}, picture {}, GPU {:.1f} ms",
              cap, 1000.0 * double(n) / sum, 1000.0 * double(low) / slow, s[n / 2], waited / double(n),
              gtav::g_lsfg_hold_off.load(std::memory_order_relaxed) ? "off" : "on",
              gtav::g_detail.load(std::memory_order_relaxed), Battery(), Charging() ? " charging" : "", REXCVAR_GET(gtav_picture),
              renut::frame_stats::Get().gpu_ms);
  ms.clear();
  sum = waited = 0;
}

// frame_cap "Auto". High: 55 and the short GPU budget. Low: the usual budget, and 55 still (or 30 doubled).
void Auto(Clock::time_point now, double frame_ms, double wait_ms) {
  static const bool frame_gen = REXCVAR_GET(gtav_auto_frame_gen);
  static bool high = false;
  static double frame = 33.3, work = 33.3;
  static Clock::time_point changed = now, holds = now;
  static double pause = 10;  // doubled when 55 did not last, so a scene at the edge does not switch back and forth
  if (frame_ms < 250) {  // not over loads
    frame += (frame_ms - frame) * 0.04;
    work += (frame_ms - wait_ms - work) * 0.04;
  }
  // Down below 33 real fps. Up when a frame's work would give 42 fps or more; without frame generation from 36 on, as
  // the low state's own GPU budget (26 ms) must not hold it there. Each held for a while first.
  const bool wants_change = high ? frame > 30.3 : work < (frame_gen ? 23.8 : 27.5);
  if (!wants_change) holds = now;
  const double held = std::chrono::duration<double>(now - holds).count();
  const double since = std::chrono::duration<double>(now - changed).count();
  if (wants_change && held > (high ? 2.0 : 4.0) && since > (high ? 3.0 : pause)) {
    if (high)
      pause = since < 20.0 ? std::min(pause * 2, 160.0) : 10.0;
    high = !high;
    changed = holds = now;
    static uint32_t changes = 0;
    if (++changes <= 200)
      REXLOG_INFO("[auto fps] {} (a frame {:.1f} ms, its work {:.1f} ms)",
                  high        ? "up to 55 real fps, the short GPU budget"
                  : frame_gen ? "30 fps with frame generation"
                              : "up to 55 real fps, the usual GPU budget",
                  frame, work);
  }
  Mode(high || !frame_gen ? kHigh : 30, frame_gen && !high, high);
}

}  // namespace

namespace gtav {

int SafeCap(int fps) {
  static const bool on = REXCVAR_GET(gtav_vehicle_safe_cap);
  return on && (fps <= 0 || (fps > kHigh && fps < 65)) ? kHigh : fps;
}

void NoteLimiterWait(double ms) { g_wait_ms.fetch_add(ms, std::memory_order_relaxed); }
void NoteGameLimiter(double ms) { g_game_wait_ms += ms; }

void BeforeGameLimiter(uint8_t* base) {
  static Clock::time_point last = Clock::now();
  const Clock::time_point now = Clock::now();
  const double frame_ms = std::chrono::duration<double, std::milli>(now - last).count();
  last = now;
  // The two limiters wait side by side: the longer one is what the frame could be shorter by.
  const double wait_ms = std::max(g_wait_ms.exchange(0, std::memory_order_relaxed), g_game_wait_ms);
  g_game_wait_ms = 0;
  int cap = BlurFrameCapNow();
  gtav::ClocksForMode(cap);
  gtav::ClocksFrame(frame_ms);
  gtav::hold::Frame(frame_ms);
  gtav::settings::ApplyPicture();
  ProfileGpu(frame_ms);
  if (!Bench(now, frame_ms, wait_ms)) {
    // 2026-12-24 (the user: the profiles are "about overclocking, not visuals at all"): Battery, Balanced and Performance
    // are clocks only (gtav_clocks.cpp). The same limit of 55, resolution and detail in all three.
    const bool profile = cap <= -4 && cap >= -6;
    static int generation = 0;
    if (const int want = REXCVAR_GET(gtav_frame_generation); want != generation) {
      generation = want;
      if (want) REXCVAR_SET(gtav_frame_motion, want == 2);
      REXLOG_INFO("[frame generation] {}", want == 0 ? "switched off" : want == 1 ? "Lossless Scaling" : "own, any frame rate");
    }
    const bool own = generation == 2 && renut::gpu::temporal::FrameMotionOn();  // false: its shaders failed
    if (generation && !own) {  // LSFG, whatever the mode: 30 real frames, each with one made between
      Mode(30, PairsFit(now, frame_ms, wait_ms), false);
    } else if (profile) {
      Mode(kHigh, false, true);
    } else if (cap == -3) {
      Auto(now, frame_ms, wait_ms);
    } else {
      const bool fast = cap <= 0 || cap > 30;
      Mode(0, false, fast);
    }
    if (own) g_lsfg_hold_off.store(false, std::memory_order_relaxed);
    if (REXCVAR_GET(gtav_temporal)) {
      const int cap_mode = g_cap_now.load(std::memory_order_relaxed);
      if (generation && !own)
        g_gpu_budget_us.store(24000, std::memory_order_relaxed);  // room for the frame between
      else if (cap_mode == 0 || cap_mode > REXCVAR_GET(gtav_balanced_fps))
      {
        // 2026-12-25: where the CPU holds the frame, the GPU's spare time goes into lines (console, 2aa6d81e: 540 lines
        // at 21.6 ms of GPU in frames of 33.8). Where the GPU holds it, 85 % of the frame is under its own time, so this
        // never keeps the lines up.
        static double smooth_ms = 25.0;
        if (frame_ms < 100.0) smooth_ms += (frame_ms - smooth_ms) * 0.02;
        const int32_t least = Charging() ? REXCVAR_GET(gtav_temporal_charging_us) : REXCVAR_GET(gtav_temporal_battery_us);
        g_gpu_budget_us.store(std::clamp(int32_t(smooth_ms * 850.0), least, std::max(least, int32_t(30000))),
                              std::memory_order_relaxed);
      }
    }
    const int cap_now = g_cap_now.load(std::memory_order_relaxed);
    Detail(!profile && REXCVAR_GET(gtav_auto_detail), now, cap_now ? cap_now : cap, frame_ms, wait_ms);
  }
  if (const int override_cap = g_cap_now.load(std::memory_order_relaxed)) cap = override_cap;
  Played(frame_ms, wait_ms, SafeCap(cap));
  const uint32_t want = cap > 0 && cap <= 30 ? 2 : 0;
  if (Load32(base, kFrameIntervalVblanks) != want) Store32(base, kFrameIntervalVblanks, want);
}

}  // namespace gtav

// scrThread's per-frame update (see the top). Every script thread runs on the one script update thread.
REX_EXTERN(__imp__sub_835243F0);
REX_HOOK_RAW(sub_835243F0) {
  constexpr uint32_t kTimeStep = 0x839C7844, kFlagA = 0x83DDD629, kFlagB = 0x839C784C;
  const uint32_t thread = ctx.r3.u32;
  static const bool on = REXCVAR_GET(gtav_script_timer_carry);
  if (on && thread >= 0x10000 && (base[kFlagA] == 0 || base[kFlagB] != 0)) {
    const float ms = std::bit_cast<float>(Load32(base, kTimeStep)) * 1000.0f;  // the game's own product
    if (ms > 0.0f && ms < 1000.0f) {
      static std::unordered_map<uint32_t, float> carries;
      float& carry = carries[thread];
      carry += ms - std::trunc(ms);
      if (carry >= 1.0f) {
        carry -= 1.0f;
        Store32(base, thread + 28, Load32(base, thread + 28) + 1);
        Store32(base, thread + 32, Load32(base, thread + 32) + 1);
      }
    }
  }
  __imp__sub_835243F0(ctx, base);
}
