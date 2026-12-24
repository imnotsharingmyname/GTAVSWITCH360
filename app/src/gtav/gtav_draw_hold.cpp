// GTAVSWITCH360 (2026-12-24): distant sun shadows and the reflection map drawn less often. EXPERIMENTAL.
//
// Off by default since its first console session (2026-12-24, battery, 1080p): 43.9 ms a frame with and 43.9 ms without
// ([hold compare], minutes 3 to 8). Only 12 % of the shadow layers were held: the view moves too far between frames.
//
// The schedule is LARecomp's (github.com/mzzvxm/larecomp, GPL-3.0-only with section 7 terms, Copyright the LARecomp
// authors; src/gpu/cascade_schedule_rules.h): near cascades every frame, the third every 2nd, the fourth every 4th, and
// at once when what a cascade covers has moved. No code of it is used: that port replaces its renderer's cascades, this
// one works inside GTA V's own.
//
// GTA V draws four sun shadow layers of 640x640, one below the other, into one 640x2560 depth target each frame and
// resolves it into the texture the lighting samples (sub_82748ED8, the "Cascaded Shadows" phase). In the console's log
// of 2026-12-24 that was 615 of about 1800 draws a frame. A layer held here
//  - is not drawn (its setup and its entities are left out of the draw list),
//  - is not resolved: the resolve is split into the strips that were drawn, so the texture keeps the layer's last picture
//    (gtav::hold::ResolveStrips, asked by gpu/d3d/hooks/draw.cpp),
//  - and is looked up where it was drawn: its box, scale and offset are put back to those of that picture. The game's sun
//    turns a little each frame and all four layers share one sun matrix, so the offset is moved by what the turn does at
//    the layer's middle (the rest, over a layer's width, is about a centimetre).
// The game fills one of two layouts while the other is drawn (the index at +20832), so what was decided goes with the
// layout, and a layer is only left out when the picture in the texture is the very one its layout was put back to.
//
// The "Paraboloid Reflection" phase (sub_82751A40: six 128x128 faces, 276 draws) is left out every other frame, on the
// frames that draw a distant shadow layer; its textures keep the last picture.

#include "gtav_draw_hold.h"

#include "gtav_script_call.h"
#include "renut_engine/perf/frame_stats.h"

#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/ppc.h>

#include <atomic>
#include <bit>
#include <cmath>
#include <cstring>

REXCVAR_DEFINE_INT32(gtav_shadow_hold, 0, "GTAV",
                     "EXPERIMENTAL. Distant sun shadows drawn less often while the view moves little. 0: every layer each "
                     "frame, 1: the two distant layers in turn, 2: the third layer every 2nd frame, the fourth every 4th")
    .range(0, 2);
REXCVAR_DEFINE_DOUBLE(gtav_shadow_hold_travel, 2.0, "GTAV",
                      "gtav_shadow_hold: a layer is drawn at once when its middle moved more than this many percent of its "
                      "width since it was drawn")
    .range(0.0, 20.0);
REXCVAR_DEFINE_BOOL(gtav_reflection_hold, false, "GTAV",
                    "EXPERIMENTAL. The reflection map (cars, windows) drawn every 2nd frame");
REXCVAR_DEFINE_INT32(gtav_hold_compare_s, 0, "GTAV",
                     "Switches both holds off and on in turn, this many seconds each, and logs the frame and GPU time of "
                     "both ([hold compare]). 0: no comparison")
    .range(0, 600);

REX_EXTERN(__imp__sub_82709C78);  // the shadow phase's update
REX_EXTERN(__imp__sub_82748ED8);  // its draw list
REX_EXTERN(__imp__sub_827283C8);  // one layer's setup
REX_EXTERN(__imp__sub_82730028);  // a phase's entities
REX_EXTERN(__imp__sub_826C6838);  // a draw list callback of four words
REX_EXTERN(__imp__sub_8265D510);  // puts a callback of four words in the draw list
REX_EXTERN(__imp__sub_82751A40);  // the reflection phase's draw list

namespace {

using gtav::script::Load32;
using gtav::script::Store32;

constexpr uint32_t kShadows = 0x83AEA730, kFrames = kShadows + 3040, kFrameSize = 4752;
constexpr uint32_t kIndex = kShadows + 20832, kMode = kShadows + 2700, kActive = kShadows + 2209, kWipe = kShadows + 2211;
constexpr uint32_t kSunColumns = 80, kScale = 144, kOffset = 208, kViewport = 288, kViewportSize = 960;
constexpr uint32_t kSphere = 4128, kBoxMin = 4192, kBoxMax = 4256, kDepths = 4320, kCount = 4720;
constexpr uint32_t kMagic = 0xC5CADE00;  // the first word of this file's own callback; the game passes state ids
constexpr int kLayers = 4;

struct Vec {
  float x = 0, y = 0, z = 0;
};
Vec LoadVec(const uint8_t* base, uint32_t a) {
  return {std::bit_cast<float>(Load32(base, a)), std::bit_cast<float>(Load32(base, a + 4)),
          std::bit_cast<float>(Load32(base, a + 8))};
}
float Dot(const Vec& a, const Vec& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

// The sun's axes: the frame keeps them as columns (the shader's x * c0 + y * c1 + z * c2).
struct Sun {
  Vec row[3];
};
Sun LoadSun(const uint8_t* base, uint32_t frame) {
  const Vec c0 = LoadVec(base, frame + kSunColumns), c1 = LoadVec(base, frame + kSunColumns + 16),
            c2 = LoadVec(base, frame + kSunColumns + 32);
  return {{{c0.x, c1.x, c2.x}, {c0.y, c1.y, c2.y}, {c0.z, c1.z, c2.z}}};
}

// A layer as it was drawn.
struct Snapshot {
  uint32_t serial = 0;  // the update that drew it, 0: none
  Sun sun;
  Vec middle, scale;  // in the sun's axes
  uint8_t vectors[6][16];
  uint8_t viewport[kViewportSize];
};
constexpr uint32_t kVectors[6] = {kScale, kOffset, kSphere, kBoxMin, kBoxMax, kDepths};

Snapshot g_drawn[kLayers];  // the update thread's
uint32_t g_serial = 0;      // updates so far
// Per layout; written by the update, read by the build of that layout after the game has swapped them.
struct Layout {
  uint32_t held = 0;
  uint32_t serial = 0;
  uint32_t picture[kLayers] = {};  // the update each layer's picture is from
};
Layout g_layouts[2];
uint32_t g_built[kLayers] = {};  // the build thread's: the picture the texture has

std::atomic<bool> g_off{false};  // the comparison's half without
std::atomic<uint32_t> g_layers_drawn{0}, g_layers_held{0}, g_reflections_drawn{0}, g_reflections_held{0};
std::atomic<uint32_t> g_strips{0};         // for the next resolve of the shadow target: bit 31 and the held layers
std::atomic<uint32_t> g_split{0};

int ShadowMode() { return g_off.load(std::memory_order_relaxed) ? 0 : REXCVAR_GET(gtav_shadow_hold); }

Vec Middle(const uint8_t* base, uint32_t frame, int i) {
  const Vec lo = LoadVec(base, frame + kBoxMin + 16 * i), hi = LoadVec(base, frame + kBoxMax + 16 * i);
  return {(lo.x + hi.x) * 0.5f, (lo.y + hi.y) * 0.5f, (lo.z + hi.z) * 0.5f};
}

void Take(const uint8_t* base, uint32_t frame, int i) {
  Snapshot& s = g_drawn[i];
  s.serial = g_serial;
  s.sun = LoadSun(base, frame);
  s.middle = Middle(base, frame, i);
  s.scale = LoadVec(base, frame + kScale + 16 * i);
  for (int k = 0; k < 6; ++k) std::memcpy(s.vectors[k], base + frame + kVectors[k] + 16 * i, 16);
  std::memcpy(s.viewport, base + frame + kViewport + kViewportSize * i, kViewportSize);
}

bool MayHold(const uint8_t* base, uint32_t frame, int i, const Sun& sun) {
  const Snapshot& s = g_drawn[i];
  if (!s.serial) return false;
  const Vec scale = LoadVec(base, frame + kScale + 16 * i);
  // A new width (another field of view, another tuning): drawn. NaNs fail every one of these tests too.
  if (!(std::fabs(scale.x - s.scale.x) <= 0.002f * std::fabs(s.scale.x)) ||
      !(std::fabs(scale.y - s.scale.y) <= 0.002f * std::fabs(s.scale.y)))
    return false;
  for (int k = 0; k < 3; ++k)  // the sun jumped (a time set by a script, a cutscene): drawn
    if (!(Dot(sun.row[k], s.sun.row[k]) > 0.999999f * Dot(sun.row[k], sun.row[k]))) return false;
  const Vec now = Middle(base, frame, i);
  const float travel = float(REXCVAR_GET(gtav_shadow_hold_travel)) * 0.01f;
  return std::fabs((now.x - s.middle.x) * s.scale.x) <= travel && std::fabs((now.y - s.middle.y) * s.scale.y) <= travel;
}

// Layer i of the frame put back to its picture's.
void PutBack(uint8_t* base, uint32_t frame, int i, const Sun& sun) {
  const Snapshot& s = g_drawn[i];
  for (int k = 0; k < 6; ++k) std::memcpy(base + frame + kVectors[k] + 16 * i, s.vectors[k], 16);
  std::memcpy(base + frame + kViewport + kViewportSize * i, s.viewport, kViewportSize);
  // The layer's middle in the world, by the axes of then; where today's axes put it; the difference into the offset.
  const Vec& m = s.middle;
  const Vec w = {s.sun.row[0].x * m.x + s.sun.row[1].x * m.y + s.sun.row[2].x * m.z,
                 s.sun.row[0].y * m.x + s.sun.row[1].y * m.y + s.sun.row[2].y * m.z,
                 s.sun.row[0].z * m.x + s.sun.row[1].z * m.y + s.sun.row[2].z * m.z};
  const float was[3] = {m.x, m.y, m.z}, scale[3] = {s.scale.x, s.scale.y, s.scale.z};
  for (int k = 0; k < 3; ++k) {
    const uint32_t at = frame + kOffset + 16 * i + 4 * k;
    const float offset = std::bit_cast<float>(Load32(base, at)) + scale[k] * (was[k] - Dot(sun.row[k], w));
    Store32(base, at, std::bit_cast<uint32_t>(offset));
  }
}

thread_local const Layout* t_layout = nullptr;  // set while the shadow phase builds its list
thread_local uint32_t t_held = 0;

}  // namespace

namespace gtav::hold {

uint32_t ResolveStrips() {
  if (!g_strips.load(std::memory_order_relaxed)) return 0;
  return g_strips.exchange(0, std::memory_order_relaxed);
}
void NoteSplit() { g_split.fetch_add(1, std::memory_order_relaxed); }

void Frame(double frame_ms) {
  static double ms = 0, all_ms[2] = {}, gpu_ms[2] = {};
  static uint32_t frames = 0, counted[2] = {};
  static int part = -1;
  static double part_ms = 0;
  if (frame_ms >= 250) return;  // a load
  ms += frame_ms, ++frames;
  if (const int seconds = REXCVAR_GET(gtav_hold_compare_s); seconds > 0) {
    part_ms += frame_ms;
    if (part < 0 || part_ms > seconds * 1000.0) {
      part = part < 0 ? 0 : part + 1;
      part_ms = 0;
      g_off.store((part & 1) != 0, std::memory_order_relaxed);
      if (part && part % 2 == 0 && counted[0] && counted[1])
        REXLOG_INFO("[hold compare] with: {:.2f} ms a frame, GPU {:.2f} ms ({} frames); without: {:.2f} ms, GPU {:.2f} ms "
                    "({} frames)", all_ms[0] / counted[0], gpu_ms[0] / counted[0], counted[0], all_ms[1] / counted[1],
                    gpu_ms[1] / counted[1], counted[1]);
    } else if (part_ms > 1000.0) {  // the first second is the change's own
      const int k = part & 1;
      all_ms[k] += frame_ms, gpu_ms[k] += renut::frame_stats::Get().gpu_ms, ++counted[k];
    }
  } else if (part >= 0) {
    part = -1;
    g_off.store(false, std::memory_order_relaxed);
  }
  if (ms < 60000) return;
  REXLOG_INFO("[hold] {} frames: shadow layers {} drawn, {} held, {} resolves in strips; reflections {} drawn, {} held",
              frames, g_layers_drawn.exchange(0), g_layers_held.exchange(0), g_split.exchange(0),
              g_reflections_drawn.exchange(0), g_reflections_held.exchange(0));
  ms = 0, frames = 0;
}

}  // namespace gtav::hold

REX_HOOK_RAW(sub_82709C78) {
  const uint32_t phase = ctx.r3.u32;
  const bool runs = int32_t(Load32(base, phase + 20)) != -1 && base[kActive] != 0;  // its own early return
  __imp__sub_82709C78(ctx, base);
  if (!runs) return;
  const uint32_t index = Load32(base, kIndex) & 1;
  const uint32_t frame = kFrames + index * kFrameSize;
  if (++g_serial == 0) g_serial = 1;
  Layout& layout = g_layouts[index];
  layout.held = 0;
  layout.serial = g_serial;
  const int mode = ShadowMode();
  if (mode == 0 || Load32(base, kMode) != 0 || Load32(base, frame + kCount) != kLayers) {
    for (int i = 0; i < kLayers; ++i) g_drawn[i].serial = 0, layout.picture[i] = g_serial;
    return;
  }
  const Sun sun = LoadSun(base, frame);
  for (int i = 0; i < kLayers; ++i) {
    // The frame of the four each distant layer has as its own, so that no frame draws both.
    const bool turn = i < 2 || (i == 2 ? (g_serial & 1) == 1 : mode == 1 ? (g_serial & 1) == 0 : (g_serial & 3) == 0);
    if (!turn && g_serial - g_drawn[i].serial < 4 && MayHold(base, frame, i, sun)) {
      PutBack(base, frame, i, sun);
      layout.held |= 1u << i;
    } else if (i >= 2) {
      Take(base, frame, i);
    } else {
      g_drawn[i].serial = g_serial;
    }
    layout.picture[i] = g_drawn[i].serial;
  }
}

REX_HOOK_RAW(sub_82748ED8) {
  const Layout& layout = g_layouts[(Load32(base, kIndex) ^ 1) & 1];
  const bool draws = int32_t(Load32(base, ctx.r3.u32 + 20)) != -1 && base[kActive] != 0;
  uint32_t held = 0;
  if (base[kWipe] != 0) std::memset(g_built, 0, sizeof(g_built));  // the whole map is about to be cleared
  if (draws) {
    for (int i = 0; i < kLayers; ++i)
      if ((layout.held >> i & 1) && layout.picture[i] && g_built[i] == layout.picture[i]) held |= 1u << i;
  }
  t_layout = draws ? &layout : nullptr;
  t_held = held;
  __imp__sub_82748ED8(ctx, base);
  t_layout = nullptr;
  t_held = 0;
}

REX_HOOK_RAW(sub_827283C8) {
  if (!t_layout) return __imp__sub_827283C8(ctx, base);
  const uint32_t layer = ctx.r4.u32;
  if (layer == 0 && t_held) {
    // The held layers, in the draw list's own order, for the resolve that ends this pass.
    const PPCContext saved = ctx;
    const uint32_t sp = (ctx.r1.u32 - 192) & ~15u, args = sp + 128;
    Store32(base, args, kMagic | t_held);
    for (int k = 1; k < 4; ++k) Store32(base, args + 4 * k, 0);
    ctx.r1.u64 = sp;
    ctx.r3.u64 = 0x826C6838;
    ctx.r4.u64 = 0;
    ctx.r5.u64 = args, ctx.r6.u64 = args + 4, ctx.r7.u64 = args + 8, ctx.r8.u64 = args + 12;
    __imp__sub_8265D510(ctx, base);
    ctx = saved;
  }
  if (layer < kLayers) {
    if (t_held >> layer & 1) {
      g_layers_held.fetch_add(1, std::memory_order_relaxed);
      return;
    }
    g_built[layer] = t_layout->picture[layer];
    g_layers_drawn.fetch_add(1, std::memory_order_relaxed);
  }
  __imp__sub_827283C8(ctx, base);
}

REX_HOOK_RAW(sub_82730028) {
  if (t_layout && ctx.r5.u32 < kLayers && (t_held >> ctx.r5.u32 & 1)) return;
  __imp__sub_82730028(ctx, base);
}

REX_HOOK_RAW(sub_826C6838) {
  if ((ctx.r3.u32 & 0xFFFFFF00u) == kMagic) {
    g_strips.store(0x80000000u | (ctx.r3.u32 & 0xF), std::memory_order_relaxed);
    return;
  }
  __imp__sub_826C6838(ctx, base);
}

REX_HOOK_RAW(sub_82751A40) {
  static bool skipped = true;  // the phase's build thread only: never two frames in a row without
  static uint32_t shadow = 0;  // the shadow layout of the frame before: unchanged where the sun casts none
  if (int32_t(Load32(base, ctx.r3.u32 + 20)) == -1) return __imp__sub_82751A40(ctx, base);
  const uint32_t serial = g_layouts[(Load32(base, kIndex) ^ 1) & 1].serial;
  const bool shadows_run = serial != shadow;
  shadow = serial;
  const bool on = REXCVAR_GET(gtav_reflection_hold) && !g_off.load(std::memory_order_relaxed);
  // With the shadows' own turns: the third layer is drawn on odd updates, the reflections on even ones.
  if (on && !skipped && (!shadows_run || (serial & 1))) {
    skipped = true;
    g_reflections_held.fetch_add(1, std::memory_order_relaxed);
    return;
  }
  skipped = false;
  g_reflections_drawn.fetch_add(1, std::memory_order_relaxed);
  __imp__sub_82751A40(ctx, base);
}
