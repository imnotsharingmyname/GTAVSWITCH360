// GTAVSWITCH360 (2026-12-24, EXPERIMENTAL, gtav_temporal; gtav_picture 4 and 5 set it): the 3D drawn at fewer lines, each
// frame shifted by a part of a pixel, and put together over the frames at the display's size (ui_temporal_ps.hlsl). It
// takes the place of SMAA and of FSR 1's enlarging pass; RCAS sharpens it as before.
//
// The camera: RAGE's vertex shaders have world, world-view, world-view-projection and the inverse view in c0-c15 (checked
// against the matrices logged on the console on 2026-06-05: the products agree, 16:9, near plane 0.5). A draw belongs to
// the scene when it covers a whole 16:9 depth target and its c4-c11 are such a pair. The first of a frame gives the
// frame's camera. No motion of single objects is known: the shader holds the history to the colours around the pixel.
#include "renut_engine/gpu/render/temporal.h"

#include <bit>
#include <cmath>
#include <cstring>
#include <initializer_list>
#include <memory>

#include "renut_engine/gpu/backend/backend.h"
#include "renut_engine/gpu/backend/gpu_profile.h"
#include "renut_engine/gpu/backend/video.h"
#include "renut_engine/gpu/log.h"
#include "renut_engine/gpu/render/surfaces.h"
#include "renut_engine/gpu/render/textures.h"
#include <rex/cvar.h>

#include "host_shaders/smaa_vs.spirv.h"
#include "host_shaders/ui_flow_ps.spirv.h"
#include "host_shaders/ui_flow_sum_ps.spirv.h"
#include "host_shaders/ui_frame_ps.spirv.h"
#include "host_shaders/ui_luma_ps.spirv.h"
#include "host_shaders/ui_motion_ps.spirv.h"
#include "host_shaders/ui_steer_a_ps.spirv.h"
#include "host_shaders/ui_steer_b_ps.spirv.h"
#include "host_shaders/ui_steer_c_ps.spirv.h"
#include "host_shaders/ui_steer_in_ps.spirv.h"
#include "host_shaders/ui_temporal_net_ps.spirv.h"
#include "host_shaders/ui_temporal_ps.spirv.h"
#if defined(PLUME_DEKO3D)
#include "host_shaders/smaa_vs.deko3d.h"
#include "host_shaders/ui_flow_ps.deko3d.h"
#include "host_shaders/ui_flow_sum_ps.deko3d.h"
#include "host_shaders/ui_frame_ps.deko3d.h"
#include "host_shaders/ui_luma_ps.deko3d.h"
#include "host_shaders/ui_motion_ps.deko3d.h"
#include "host_shaders/ui_steer_a_ps.deko3d.h"
#include "host_shaders/ui_steer_b_ps.deko3d.h"
#include "host_shaders/ui_steer_c_ps.deko3d.h"
#include "host_shaders/ui_steer_in_ps.deko3d.h"
#include "host_shaders/ui_temporal_net_ps.deko3d.h"
#include "host_shaders/ui_temporal_ps.deko3d.h"
#endif
#if defined(_WIN32)
#include "host_shaders/smaa_vs.dxil.h"
#include "host_shaders/ui_flow_ps.dxil.h"
#include "host_shaders/ui_flow_sum_ps.dxil.h"
#include "host_shaders/ui_frame_ps.dxil.h"
#include "host_shaders/ui_luma_ps.dxil.h"
#include "host_shaders/ui_motion_ps.dxil.h"
#include "host_shaders/ui_steer_a_ps.dxil.h"
#include "host_shaders/ui_steer_b_ps.dxil.h"
#include "host_shaders/ui_steer_c_ps.dxil.h"
#include "host_shaders/ui_steer_in_ps.dxil.h"
#include "host_shaders/ui_temporal_net_ps.dxil.h"
#include "host_shaders/ui_temporal_ps.dxil.h"
#endif

REXCVAR_DEFINE_BOOL(gtav_temporal, false, "GTAV",
                    "EXPERIMENTAL: the 3D picture enlarged with the frames before it (camera motion from the depth), "
                    "instead of SMAA and FSR 1. Set by gtav_picture = 4 and 5");
REXCVAR_DEFINE_BOOL(gtav_temporal_net, false, "GTAV",
                    "EXPERIMENTAL: a small network trained on moving scenes steers how gtav_temporal puts the frames together "
                    "(ui_steer_*_ps.hlsl). false: its fixed rules");
REXCVAR_DEFINE_BOOL(gtav_temporal_dynamic, true, "GTAV",
                    "gtav_picture 4 and 5: the 3D between 468 and 720 lines by the GPU's time a frame (false: "
                    "gtav_temporal_height lines always)");
REXCVAR_DEFINE_BOOL(gtav_frame_motion, false, "GTAV",
                    "EXPERIMENTAL: the generated frame between two real ones made from the camera's own motion, at the "
                    "display's full size, instead of LSFG's search for motion in the finished pictures");

namespace renut::gpu::temporal {

bool g_on = false;
bool g_enlarge = false;

namespace {

constexpr plume::RenderFormat kFormat = plume::RenderFormat::R10G10B10A2_UNORM;
constexpr plume::RenderFormat kMotionFormat = plume::RenderFormat::R16G16_FLOAT;
constexpr uint32_t kMotionWidth = 640, kMotionHeight = 360;
constexpr plume::RenderFormat kLumaFormat = plume::RenderFormat::R8_UNORM;
constexpr uint32_t kLumaWidth = 320, kLumaHeight = 180, kFlowWidth = 160, kFlowHeight = 90;

struct Matrix {
  double m[4][4] = {};
};

Matrix operator*(const Matrix &a, const Matrix &b) {
  Matrix r;
  for (int i = 0; i < 4; ++i)
    for (int j = 0; j < 4; ++j)
      for (int k = 0; k < 4; ++k)
        r.m[i][j] += a.m[i][k] * b.m[k][j];
  return r;
}

bool Invert(const Matrix &in, Matrix &out) {
  double a[4][8] = {};
  for (int i = 0; i < 4; ++i) {
    for (int j = 0; j < 4; ++j)
      a[i][j] = in.m[i][j];
    a[i][4 + i] = 1.0;
  }
  for (int c = 0; c < 4; ++c) {
    int p = c;
    for (int r = c + 1; r < 4; ++r)
      if (std::abs(a[r][c]) > std::abs(a[p][c]))
        p = r;
    if (!(std::abs(a[p][c]) > 1e-12))
      return false;
    std::swap(a[p], a[c]);
    const double d = 1.0 / a[c][c];
    for (double &v : a[c])
      v *= d;
    for (int r = 0; r < 4; ++r) {
      if (r == c)
        continue;
      const double f = a[r][c];
      for (int j = 0; j < 8; ++j)
        a[r][j] -= f * a[c][j];
    }
  }
  for (int i = 0; i < 4; ++i)
    for (int j = 0; j < 4; ++j)
      out.m[i][j] = a[i][4 + j];
  return true;
}

float Big(const uint8_t *p) {
  uint32_t bits;
  std::memcpy(&bits, p, 4);
  return std::bit_cast<float>(__builtin_bswap32(bits));
}
Matrix Read(const uint8_t *p) {
  Matrix r;
  for (int i = 0; i < 16; ++i)
    r.m[i / 4][i % 4] = Big(p + i * 4);
  return r;
}

struct Camera {
  bool valid = false;
  Matrix view_projection;  // rows times it: world to clip
  double eye[3] = {};
  double zoom = 0.0;
};

struct Target {
  std::unique_ptr<plume::RenderTexture> texture;
  std::unique_ptr<plume::RenderTextureView> view;
  std::unique_ptr<plume::RenderFramebuffer> framebuffer;
  uint32_t slot = kInvalidDescriptor;
  plume::RenderTextureLayout layout = plume::RenderTextureLayout::UNKNOWN;
  void Release() {
    if (slot != kInvalidDescriptor)
      Video::FreeTextureSlotLocked(slot);
    slot = kInvalidDescriptor;
    Video::RetireLocked(std::move(framebuffer));
    Video::RetireLocked(std::move(view));
    Video::RetireLocked(std::move(texture));
    layout = plume::RenderTextureLayout::UNKNOWN;
  }
};

// The network's targets: what it looks at (half the output's size), its values (a quarter; 8 in two pictures, by turns)
// and its four answers.
struct Steer {
  bool failed = false;
  std::unique_ptr<plume::RenderShader> ps[5];  // in, a, b, c, the steered ui_temporal_ps
  std::unique_ptr<plume::RenderPipeline> pipeline[5];
  Target in, value[2][2], answer;
  std::unique_ptr<plume::RenderFramebuffer> pair[2];
  uint32_t width = 0, height = 0;
  void Release() {
    for (auto &f : pair)
      Video::RetireLocked(std::move(f));
    for (Target *t : {&in, &value[0][0], &value[0][1], &value[1][0], &value[1][1], &answer})
      t->Release();
    width = height = 0;
  }
} g_steer;

struct Pass {
  bool failed = false;
  std::unique_ptr<plume::RenderShader> vs, ps;
  std::unique_ptr<plume::RenderPipeline> pipeline;
  Target history[2];
  uint32_t width = 0, height = 0;
  uint32_t newest = 0;
  uint64_t resolved_frame = 0;  // the frame 'newest' was drawn in
  bool history_valid = false;
} g_pass;

Camera g_now, g_last;
HostSurface *g_depth = nullptr;
float g_depth_scale = 1.0f, g_depth_offset = 0.0f;  // clip z = depth * scale + offset
uint64_t g_depth_writes = 0;
uint64_t g_frame = 0;
float g_shift[2] = {};
// For the log, a minute at a time.
struct Counts {
  uint32_t frames = 0, resolved = 0, fresh = 0, no_camera = 0, depth_written = 0, cuts = 0, other_view = 0, net = 0;
  uint64_t shifted = 0, shifted_small = 0, others = 0;
} g_counts;

double Halton(uint32_t i, uint32_t base) {
  double f = 1.0, r = 0.0;
  for (; i; i /= base) {
    f /= base;
    r += f * (i % base);
  }
  return r;
}

bool MakeTarget(VideoState &s, Target &t, uint32_t width, uint32_t height, plume::RenderFormat format,
                const char *name) {
  t.Release();
  t.texture = s.device->createTexture(plume::RenderTextureDesc::ColorTarget(width, height, format));
  if (t.texture) {
    t.texture->setName(name);
    t.view = t.texture->createTextureView(plume::RenderTextureViewDesc::Texture2D(format));
  }
  if (t.view)
    t.slot = Video::AllocateTextureSlotLocked();
  if (t.slot != kInvalidDescriptor) {
    Video::SetTextureSlotLocked(t.slot, t.texture.get(), t.view.get());
    const plume::RenderTexture *colors[1] = {t.texture.get()};
    t.framebuffer = s.device->createFramebuffer(plume::RenderFramebufferDesc(colors, 1, nullptr));
  }
  if (!t.framebuffer)
    t.Release();
  return t.framebuffer != nullptr;
}

bool MakeTargets(VideoState &s, uint32_t width, uint32_t height) {
  Pass &p = g_pass;
  if (p.history[0].framebuffer && p.history[1].framebuffer && p.width == width && p.height == height)
    return true;
  p.history_valid = false;
  for (Target &t : p.history) {
    if (!MakeTarget(s, t, width, height, kFormat, "gtav temporal history")) {
      for (Target &u : p.history)
        u.Release();
      static uint32_t logged = 0;
      if (logged++ < 8)
        RGPU_WARN("[temporal] its history ({}x{}) could not be made: FSR 1 this frame", width, height);
      return false;
    }
  }
  p.width = width;
  p.height = height;
  return true;
}

// A full-screen pass of one of the shaders here into a colour format.
std::unique_ptr<plume::RenderPipeline> MakePass(VideoState &s, const plume::RenderShader *vs,
                                                const plume::RenderShader *ps, plume::RenderFormat format,
                                                uint32_t targets = 1) {
  if (!vs || !ps)
    return nullptr;
  plume::RenderGraphicsPipelineDesc desc;
  desc.pipelineLayout = s.utility_layout.get();
  desc.vertexShader = vs;
  desc.pixelShader = ps;
  desc.primitiveTopology = plume::RenderPrimitiveTopology::TRIANGLE_LIST;
  desc.cullMode = plume::RenderCullMode::NONE;
  desc.renderTargetCount = targets;
  for (uint32_t i = 0; i < targets; ++i) {
    desc.renderTargetFormat[i] = format;
    desc.renderTargetBlend[i] = plume::RenderBlendDesc::Copy();
  }
  desc.depthTargetFormat = plume::RenderFormat::UNKNOWN;
  return s.device->createGraphicsPipeline(desc);
}

struct Push {
  float rows[4][4];
  float size[4];
  uint32_t color, depth, history, flags;
};
static_assert(sizeof(Push) == kUtilityPushBytes);

void Draw(VideoState &s, const plume::RenderFramebuffer *target, const plume::RenderPipeline *pipeline, uint32_t width,
          uint32_t height, const Push &push) {
  plume::RenderCommandList *cmd = s.command_list;
  cmd->setGraphicsPipelineLayout(s.utility_layout.get());
  cmd->setGraphicsDescriptorSet(s.texture_set.get(), 0);
  cmd->setGraphicsDescriptorSet(s.sampler_set.get(), 1);
  cmd->setFramebuffer(target);
  cmd->setViewports(plume::RenderViewport(0.0f, 0.0f, float(width), float(height)));
  cmd->setScissors(plume::RenderRect(0, 0, int32_t(width), int32_t(height)));
  cmd->setPipeline(pipeline);
  cmd->setGraphicsPushConstants(0, &push, 0, sizeof(push));
  cmd->drawInstanced(3, 1, 0, 0);
}

// The frame generation's: the camera's motion and the two shaders.
struct Generator {
  bool failed = false, wanted = false;
  std::unique_ptr<plume::RenderShader> vs, motion_ps, frame_ps, luma_ps, flow_ps, sum_ps;
  std::unique_ptr<plume::RenderPipeline> motion_pipeline, frame_pipeline, luma_pipeline, flow_pipeline, sum_pipeline;
  plume::RenderFormat frame_format = plume::RenderFormat::UNKNOWN;
  Target motion;
  Target luma[2], flow, total;  // PrepareLocked's
  uint32_t luma_newest = 0;
  bool luma_valid = false;
  uint32_t made = 0, pictures = 0, unknown = 0;  // for the log
  uint64_t drawn_frame = 0;
  bool ready = false;  // the motion of the frame about to be presented
} g_generator;

bool MakePipeline(VideoState &s) {
  Pass &p = g_pass;
  if (p.pipeline)
    return true;
  if (p.failed)
    return false;
  p.vs = CreateHostShader(s.device.get(), RENUT_HOST_SHADER(smaa_vs), "smaa_vs");
  p.ps = CreateHostShader(s.device.get(), RENUT_HOST_SHADER(ui_temporal_ps), "ui_temporal_ps");
  p.pipeline = MakePass(s, p.vs.get(), p.ps.get(), kFormat);
  if (!p.pipeline) {
    p.failed = true;
    RGPU_WARN("[temporal] its shaders could not be made: FSR 1 instead");
    return false;
  }
  p.pipeline->setName("gtav temporal");
  return true;
}

constexpr plume::RenderFormat kSteerFormat = plume::RenderFormat::R8G8B8A8_UNORM;

bool MakeSteer(VideoState &s, uint32_t width, uint32_t height) {
  Steer &n = g_steer;
  if (n.failed)
    return false;
  if (!n.pipeline[4]) {
    n.ps[0] = CreateHostShader(s.device.get(), RENUT_HOST_SHADER(ui_steer_in_ps), "ui_steer_in_ps");
    n.ps[1] = CreateHostShader(s.device.get(), RENUT_HOST_SHADER(ui_steer_a_ps), "ui_steer_a_ps");
    n.ps[2] = CreateHostShader(s.device.get(), RENUT_HOST_SHADER(ui_steer_b_ps), "ui_steer_b_ps");
    n.ps[3] = CreateHostShader(s.device.get(), RENUT_HOST_SHADER(ui_steer_c_ps), "ui_steer_c_ps");
    n.ps[4] = CreateHostShader(s.device.get(), RENUT_HOST_SHADER(ui_temporal_net_ps), "ui_temporal_net_ps");
    bool good = true;
    for (int i = 0; i < 5; ++i) {
      n.pipeline[i] = MakePass(s, g_pass.vs.get(), n.ps[i].get(), i == 4 ? kFormat : kSteerFormat, i == 1 || i == 2 ? 2 : 1);
      good &= n.pipeline[i] != nullptr;
    }
    if (!good) {
      n.failed = true;
      RGPU_WARN("[temporal] the network's shaders could not be made: the fixed rules");
      return false;
    }
  }
  const uint32_t w = width / 4, h = height / 4;
  if (n.width == w && n.height == h)
    return true;
  n.Release();
  bool good = MakeTarget(s, n.in, w * 2, h * 2, kSteerFormat, "gtav steer in") &&
              MakeTarget(s, n.answer, w, h, kSteerFormat, "gtav steer answer");
  for (int i = 0; i < 2 && good; ++i) {
    good = MakeTarget(s, n.value[i][0], w, h, kSteerFormat, "gtav steer values") &&
           MakeTarget(s, n.value[i][1], w, h, kSteerFormat, "gtav steer values");
    if (good) {
      const plume::RenderTexture *colors[2] = {n.value[i][0].texture.get(), n.value[i][1].texture.get()};
      n.pair[i] = s.device->createFramebuffer(plume::RenderFramebufferDesc(colors, 2, nullptr));
      good = n.pair[i] != nullptr;
    }
  }
  if (!good) {
    n.Release();
    n.failed = true;
    RGPU_WARN("[temporal] the network's pictures could not be made: the fixed rules");
    return false;
  }
  n.width = w;
  n.height = h;
  return true;
}

// The network over this frame: its answers' slot. 'seen' is the push of ui_temporal_ps.
uint32_t RunSteer(VideoState &s, const Push &seen) {
  Steer &n = g_steer;
  const auto to = [&](std::initializer_list<Target *> list, plume::RenderTextureLayout layout) {
    plume::RenderTextureBarrier barriers[2];
    uint32_t count = 0;
    for (Target *t : list)
      if (t->layout != layout) {
        barriers[count++] = plume::RenderTextureBarrier(t->texture.get(), layout);
        t->layout = layout;
      }
    if (count)
      s.command_list->barriers(plume::RenderBarrierStage::GRAPHICS, nullptr, 0, barriers, count);
  };
  constexpr auto kWrite = plume::RenderTextureLayout::COLOR_WRITE, kRead = plume::RenderTextureLayout::SHADER_READ;
  to({&n.in}, kWrite);
  Draw(s, n.in.framebuffer.get(), n.pipeline[0].get(), n.width * 2, n.height * 2, seen);
  to({&n.in}, kRead);
  Push push{};
  push.size[0] = 0.5f / float(n.width);
  push.size[1] = 0.5f / float(n.height);
  push.color = push.depth = n.in.slot;
  to({&n.value[0][0], &n.value[0][1]}, kWrite);
  Draw(s, n.pair[0].get(), n.pipeline[1].get(), n.width, n.height, push);
  to({&n.value[0][0], &n.value[0][1]}, kRead);
  push.size[0] = 1.0f / float(n.width);
  push.size[1] = 1.0f / float(n.height);
  push.color = n.value[0][0].slot;
  push.depth = n.value[0][1].slot;
  to({&n.value[1][0], &n.value[1][1]}, kWrite);
  Draw(s, n.pair[1].get(), n.pipeline[2].get(), n.width, n.height, push);
  to({&n.value[1][0], &n.value[1][1]}, kRead);
  push.color = n.value[1][0].slot;
  push.depth = n.value[1][1].slot;
  to({&n.answer}, kWrite);
  Draw(s, n.answer.framebuffer.get(), n.pipeline[3].get(), n.width, n.height, push);
  to({&n.answer}, kRead);
  return n.answer.slot;
}

// The last frame's place of this frame's pixels, and the shift and size of the 3D. false: no such last frame.
bool Reproject(Push &push, uint32_t width, uint32_t height) {
  push.rows[0][3] = g_shift[0];
  push.rows[1][3] = g_shift[1];
  push.rows[2][3] = float(width);
  push.rows[3][3] = float(height);
  push.flags = g_depth_scale < 0.0f ? 2u : 0u;
  if (!g_now.valid || !g_last.valid)
    return false;
  double far2 = 0.0;
  for (int i = 0; i < 3; ++i)
    far2 += (g_now.eye[i] - g_last.eye[i]) * (g_now.eye[i] - g_last.eye[i]);
  if (far2 > 64.0 || std::abs(g_now.zoom / g_last.zoom - 1.0) > 0.25) {  // another camera
    ++g_counts.cuts;
    return false;
  }
  Matrix from;
  if (!Invert(g_now.view_projection, from))
    return false;
  // (u, v, depth, 1) -> this frame's clip -> the world -> the last frame's clip -> (u * w, v * w, w)
  Matrix in;
  in.m[0][0] = 2.0;
  in.m[1][1] = -2.0;
  in.m[2][2] = g_depth_scale;
  in.m[3][0] = -1.0;
  in.m[3][1] = 1.0;
  in.m[3][2] = g_depth_offset;
  in.m[3][3] = 1.0;
  const Matrix m = in * (from * g_last.view_projection);
  for (int i = 0; i < 4; ++i) {
    push.rows[i][0] = float(0.5 * (m.m[i][0] + m.m[i][3]));
    push.rows[i][1] = float(0.5 * (m.m[i][3] - m.m[i][1]));
    push.rows[i][2] = float(m.m[i][3]);
  }
  return true;
}

}  // namespace

void NewFrameLocked() {
  const bool was = g_on;
  const bool enlarged = g_enlarge;
  g_enlarge = REXCVAR_GET(gtav_temporal) && !g_pass.failed;
  g_on = g_enlarge || (g_generator.wanted && !g_generator.failed);
  if (enlarged && !g_enlarge) {
    for (Target &t : g_pass.history)
      t.Release();
    g_steer.Release();
    g_pass.history_valid = false;
  }
  if (!g_on) {
    if (was) {
      for (Target *t : {&g_generator.motion, &g_generator.luma[0], &g_generator.luma[1], &g_generator.flow, &g_generator.total})
        t->Release();
      g_generator.luma_valid = g_generator.ready = false;
      g_depth = nullptr;
      g_now = g_last = {};
    }
    return;
  }
  ++g_frame;
  g_last = g_now;
  g_now.valid = false;
  g_depth = nullptr;
  const uint32_t i = uint32_t(g_frame % 32) + 1;
  g_shift[0] = g_enlarge ? float(Halton(i, 2) - 0.5) : 0.0f;
  g_shift[1] = g_enlarge ? float(Halton(i, 3) - 0.5) : 0.0f;
  Counts &c = g_counts;
  if (++c.frames == 1800) {
    RGPU_INFO("[temporal] 1800 frames: {} put together ({} with the network, {} without a history, {} camera cuts), {} without a camera, {} "
              "with the depth written after the scene, {} draws with another view's camera; a frame: {:.0f} draws shifted ({:.0f} in smaller buffers), {:.0f} over the whole picture not",
              c.resolved, c.net, c.fresh, c.cuts, c.no_camera, c.depth_written, c.other_view, double(c.shifted) / c.frames, double(c.shifted_small) / c.frames,
              double(c.others) / c.frames);
    c = {};
  }
}

void ShiftLocked(plume::RenderViewport &viewport, HostSurface *depth, uint32_t full_width, uint32_t full_height,
                 float part, const float depth_remap[2], uint32_t vertices, const uint8_t *c0, const uint8_t *c4,
                 const uint8_t *c8, const uint8_t *c12) {
  // The whole of a 16:9 target (the shadow maps and the reflections are square or tall).
  if (std::abs(viewport.width - float(full_width)) > 0.5f || std::abs(viewport.height - float(full_height)) > 0.5f ||
      std::abs(viewport.x) > 0.51f || std::abs(viewport.y) > 0.51f ||  // half a pixel: banjo_renut_half_pixel_offset's
      std::abs(double(full_width) * 9.0 / (double(full_height) * 16.0) - 1.0) > 0.02)
    return;
  // Clip w is minus the view's z in every row of a perspective camera's pair.
  float largest = 0.0f;
  for (int r = 0; r < 4; ++r) {
    const float w = Big(c8 + r * 16 + 12), z = Big(c4 + r * 16 + 8);
    if (!(std::abs(w + z) <= 1e-3f * std::max(1.0f, std::abs(z)))) {
      ++g_counts.others;
      return;
    }
    if (r < 3)
      largest = std::max(largest, std::abs(w));
  }
  if (largest < 1e-6f) {
    ++g_counts.others;
    return;
  }
  const bool whole = part > 0.99f && part < 1.01f;  // else a smaller buffer of the same view (640x360)
  if (whole && !g_now.valid && vertices >= 60) {
    const Matrix world_view = Read(c4), clip = Read(c8), eye = Read(c12);
    Matrix view, back;
    if (Invert(world_view, back) && Invert(eye, view)) {
      const Matrix p = back * clip;
      double stray = 0.0;
      for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j)
          if (i != j && !(i == 2 && j == 3) && !(i == 3 && j == 2))
            stray = std::max(stray, std::abs(p.m[i][j]));
      if (stray < 0.05 && p.m[0][0] > 0.05 && std::abs(p.m[1][1] / p.m[0][0] / (16.0 / 9.0) - 1.0) < 0.03 &&
          std::abs(p.m[2][3] + 1.0) < 0.01) {
        // The inverse view must be this draw's own: world * view is its world-view. Another view's would smear all.
        const Matrix again = Read(c0) * view;
        double off = 0.0, off_place = 0.0;
        for (int i = 0; i < 4; ++i)
          for (int j = 0; j < 4; ++j)
            (i < 3 ? off : off_place) =
                std::max(i < 3 ? off : off_place, std::abs(again.m[i][j] - world_view.m[i][j]));
        if (!(off < 0.02 && off_place < 0.25)) {  // 0.046 at most in the recorded samples, thousands of metres out
          ++g_counts.other_view;
        } else {
        Matrix clean;
        clean.m[0][0] = p.m[0][0];
        clean.m[1][1] = p.m[1][1];
        clean.m[2][2] = p.m[2][2];
        clean.m[2][3] = -1.0;
        clean.m[3][2] = p.m[3][2];
        g_now.view_projection = view * clean;
        for (int i = 0; i < 3; ++i)
          g_now.eye[i] = eye.m[3][i];
        g_now.zoom = p.m[0][0];
        g_now.valid = true;
        }
      }
    }
  }
  // depth = low + (z * remap scale + remap offset) * (high - low)
  const float range = viewport.maxDepth - viewport.minDepth;
  const bool remap = depth_remap[0] != 0.0f;
  const float a = range * (remap ? depth_remap[0] : 1.0f);
  const float b = viewport.minDepth + range * (remap ? depth_remap[1] : 0.0f);
  if (whole && std::abs(a) > 0.5f) {  // the scene's own range, not a slice kept for the sky or the hands
    g_depth_scale = 1.0f / a;
    g_depth_offset = -b / a;
    g_depth = depth;
    g_depth_writes = depth->writes;
  }
  viewport.x += g_shift[0] * part;  // the same part of the picture in a smaller buffer
  viewport.y += g_shift[1] * part;
  ++(whole ? g_counts.shifted : g_counts.shifted_small);
}

uint32_t ResolveLocked(uint32_t source_slot, uint32_t width, uint32_t height, uint32_t out_width, uint32_t out_height) {
  VideoState &s = State();
  Pass &p = g_pass;
  if (!g_now.valid || !g_depth || !g_depth->texture || g_depth->samples != plume::RenderSampleCount::COUNT_1) {
    ++g_counts.no_camera;
    p.history_valid = false;
    return kInvalidDescriptor;
  }
  const uint32_t depth_slot = SurfaceSampleSlotLocked(g_depth);
  if (depth_slot == kInvalidDescriptor || !MakePipeline(s) || !MakeTargets(s, out_width, out_height)) {
    p.history_valid = false;
    return kInvalidDescriptor;
  }
  Push push{};
  const bool history = Reproject(push, width, height) && p.history_valid && p.resolved_frame + 1 == g_frame;
  push.size[0] = 1.0f / float(out_width);
  push.size[1] = 1.0f / float(out_height);
  push.size[2] = float(out_width);
  push.size[3] = float(out_height);
  Target &old = p.history[p.newest], &fresh = p.history[p.newest ^ 1];
  push.color = source_slot;
  push.depth = depth_slot;
  push.history = old.slot;
  push.flags |= history ? 0u : 1u;

  static const uint32_t kLabel = gpu_profile::Label("temporal upscale");
  gpu_profile::Mark(s, kLabel);
  plume::RenderCommandList *cmd = s.command_list;
  if (g_depth->writes > g_depth_writes + 1)
    ++g_counts.depth_written;
  TransitionSurfaceLocked(g_depth, plume::RenderTextureLayout::SHADER_READ);
  plume::RenderTextureBarrier barriers[2];
  uint32_t count = 0;
  if (history && old.layout != plume::RenderTextureLayout::SHADER_READ) {
    barriers[count++] = plume::RenderTextureBarrier(old.texture.get(), plume::RenderTextureLayout::SHADER_READ);
    old.layout = plume::RenderTextureLayout::SHADER_READ;
  }
  if (fresh.layout != plume::RenderTextureLayout::COLOR_WRITE) {
    barriers[count++] = plume::RenderTextureBarrier(fresh.texture.get(), plume::RenderTextureLayout::COLOR_WRITE);
    fresh.layout = plume::RenderTextureLayout::COLOR_WRITE;
  }
  if (count)
    cmd->barriers(plume::RenderBarrierStage::GRAPHICS, nullptr, 0, barriers, count);
  // The network has nothing to say without a last picture.
  const bool net = history && REXCVAR_GET(gtav_temporal_net) && MakeSteer(s, out_width, out_height);
  if (net) {
    static const uint32_t kNetLabel = gpu_profile::Label("temporal network");
    gpu_profile::Mark(s, kNetLabel);
    push.flags |= RunSteer(s, push) << 8;
    gpu_profile::Mark(s, kLabel);
    ++g_counts.net;
  }
  Draw(s, fresh.framebuffer.get(), net ? g_steer.pipeline[4].get() : p.pipeline.get(), out_width, out_height, push);
  const plume::RenderTextureBarrier read(fresh.texture.get(), plume::RenderTextureLayout::SHADER_READ);
  cmd->barriers(plume::RenderBarrierStage::GRAPHICS, nullptr, 0, &read, 1);
  fresh.layout = plume::RenderTextureLayout::SHADER_READ;
  p.newest ^= 1;
  p.resolved_frame = g_frame;
  p.history_valid = true;
  ++g_counts.resolved;
  g_counts.fresh += !history;
  return fresh.slot;
}

bool DynamicOn() { return REXCVAR_GET(gtav_temporal) && REXCVAR_GET(gtav_temporal_dynamic); }

bool FrameMotionOn() { return REXCVAR_GET(gtav_frame_motion) && !g_generator.failed; }

void WantMotionLocked(bool wanted) { g_generator.wanted = wanted; }

bool MotionLocked() {
  VideoState &s = State();
  Generator &g = g_generator;
  if (!g.wanted || g.failed || g.drawn_frame == g_frame)
    return false;
  g.drawn_frame = g_frame;
  g.ready = false;
  if (!g_now.valid || !g_depth || !g_depth->texture || g_depth->samples != plume::RenderSampleCount::COUNT_1)
    return false;
  Push push{};
  if (!Reproject(push, uint32_t(g_depth->scale.Coord(int32_t(g_depth->width))),
                 uint32_t(g_depth->scale.Coord(int32_t(g_depth->height)))))
    return false;
  push.depth = SurfaceSampleSlotLocked(g_depth);
  if (push.depth == kInvalidDescriptor || !s.command_list)
    return false;
  if (!g.motion_pipeline) {
    if (!g.vs)
      g.vs = CreateHostShader(s.device.get(), RENUT_HOST_SHADER(smaa_vs), "smaa_vs");
    g.motion_ps = CreateHostShader(s.device.get(), RENUT_HOST_SHADER(ui_motion_ps), "ui_motion_ps");
    g.motion_pipeline = MakePass(s, g.vs.get(), g.motion_ps.get(), kMotionFormat);
    if (!g.motion_pipeline) {
      g.failed = true;
      RGPU_WARN("[frame motion] its shaders could not be made: LSFG instead");
      return false;
    }
  }
  if (!g.motion.framebuffer && !MakeTarget(s, g.motion, kMotionWidth, kMotionHeight, kMotionFormat, "gtav motion"))
    return false;
  static const uint32_t kLabel = gpu_profile::Label("frame motion");
  gpu_profile::Mark(s, kLabel);
  TransitionSurfaceLocked(g_depth, plume::RenderTextureLayout::SHADER_READ);
  const plume::RenderTextureBarrier write(g.motion.texture.get(), plume::RenderTextureLayout::COLOR_WRITE);
  s.command_list->barriers(plume::RenderBarrierStage::GRAPHICS, nullptr, 0, &write, 1);
  Draw(s, g.motion.framebuffer.get(), g.motion_pipeline.get(), kMotionWidth, kMotionHeight, push);
  const plume::RenderTextureBarrier read(g.motion.texture.get(), plume::RenderTextureLayout::SHADER_READ);
  s.command_list->barriers(plume::RenderBarrierStage::GRAPHICS, nullptr, 0, &read, 1);
  g.ready = true;
  return true;
}

namespace {
bool MakeFlow(VideoState &s) {
  Generator &g = g_generator;
  if (!g.sum_pipeline) {
    if (!g.vs)
      g.vs = CreateHostShader(s.device.get(), RENUT_HOST_SHADER(smaa_vs), "smaa_vs");
    g.luma_ps = CreateHostShader(s.device.get(), RENUT_HOST_SHADER(ui_luma_ps), "ui_luma_ps");
    g.flow_ps = CreateHostShader(s.device.get(), RENUT_HOST_SHADER(ui_flow_ps), "ui_flow_ps");
    g.sum_ps = CreateHostShader(s.device.get(), RENUT_HOST_SHADER(ui_flow_sum_ps), "ui_flow_sum_ps");
    g.luma_pipeline = MakePass(s, g.vs.get(), g.luma_ps.get(), kLumaFormat);
    g.flow_pipeline = MakePass(s, g.vs.get(), g.flow_ps.get(), kMotionFormat);
    g.sum_pipeline = MakePass(s, g.vs.get(), g.sum_ps.get(), kMotionFormat);
  }
  if (!g.luma_pipeline || !g.flow_pipeline || !g.sum_pipeline)
    return false;
  if (g.total.framebuffer)
    return true;
  return MakeTarget(s, g.luma[0], kLumaWidth, kLumaHeight, kLumaFormat, "gtav brightness") &&
         MakeTarget(s, g.luma[1], kLumaWidth, kLumaHeight, kLumaFormat, "gtav brightness") &&
         MakeTarget(s, g.flow, kFlowWidth, kFlowHeight, kMotionFormat, "gtav flow") &&
         MakeTarget(s, g.total, kMotionWidth, kMotionHeight, kMotionFormat, "gtav motion and flow");
}

void Fill(VideoState &s, Target &t, const plume::RenderPipeline *pipeline, uint32_t width, uint32_t height,
          const Push &push) {
  const plume::RenderTextureBarrier write(t.texture.get(), plume::RenderTextureLayout::COLOR_WRITE);
  s.command_list->barriers(plume::RenderBarrierStage::GRAPHICS, nullptr, 0, &write, 1);
  Draw(s, t.framebuffer.get(), pipeline, width, height, push);
  const plume::RenderTextureBarrier read(t.texture.get(), plume::RenderTextureLayout::SHADER_READ);
  s.command_list->barriers(plume::RenderBarrierStage::GRAPHICS, nullptr, 0, &read, 1);
}
}  // namespace

bool PrepareLocked(uint32_t current_slot, uint32_t width, uint32_t height, bool follows) {
  VideoState &s = State();
  Generator &g = g_generator;
  const bool ready = g.ready && g.motion.framebuffer;
  g.ready = false;
  if (g.failed || current_slot == kInvalidDescriptor || !s.command_list)
    return false;
  if (!MakeFlow(s)) {
    g.failed = true;
    RGPU_WARN("[frame motion] its motion search could not be made: LSFG instead");
    return false;
  }
  static const uint32_t kLabel = gpu_profile::Label("frame motion");
  gpu_profile::Mark(s, kLabel);
  g.luma_newest ^= 1;
  Push push{};
  push.rows[0][0] = 1.0f / float(width);
  push.rows[0][1] = 1.0f / float(height);
  push.color = current_slot;
  Fill(s, g.luma[g.luma_newest], g.luma_pipeline.get(), kLumaWidth, kLumaHeight, push);
  const bool known = ready && follows && g.luma_valid;
  g.luma_valid = true;
  ++g.pictures;
  g.unknown += !known;
  if (g.pictures == 1800) {
    RGPU_INFO("[frame motion] 1800 pictures at {}x{}: {} frames generated between them; {} without a known motion (shown "
              "as they are)", width, height, g.made, g.unknown);
    g.pictures = g.made = g.unknown = 0;
  }
  if (!known)
    return false;
  push.color = g.luma[g.luma_newest].slot;
  push.depth = g.luma[g.luma_newest ^ 1].slot;
  push.history = g.motion.slot;
  Fill(s, g.flow, g.flow_pipeline.get(), kFlowWidth, kFlowHeight, push);
  push.color = g.flow.slot;
  Fill(s, g.total, g.sum_pipeline.get(), kMotionWidth, kMotionHeight, push);
  return true;
}

bool GenerateLocked(uint32_t current_slot, uint32_t last_slot, float when, const plume::RenderFramebuffer *target,
                    uint32_t width, uint32_t height, plume::RenderFormat format) {
  VideoState &s = State();
  Generator &g = g_generator;
  if (current_slot == kInvalidDescriptor || last_slot == kInvalidDescriptor || !target || !s.command_list || g.failed)
    return false;
  if (!g.frame_pipeline || g.frame_format != format) {
    if (!g.frame_ps)
      g.frame_ps = CreateHostShader(s.device.get(), RENUT_HOST_SHADER(ui_frame_ps), "ui_frame_ps");
    g.frame_pipeline = MakePass(s, g.vs.get(), g.frame_ps.get(), format);
    g.frame_format = format;
    if (!g.frame_pipeline) {
      g.failed = true;
      RGPU_WARN("[frame motion] its shaders could not be made: LSFG instead");
      return false;
    }
  }
  Push push{};
  push.rows[0][0] = when;
  push.color = current_slot;
  push.depth = last_slot;         // ui_frame_ps.hlsl: last
  push.history = g.total.slot;    // motion
  static const uint32_t kLabel = gpu_profile::Label("generated frame");
  gpu_profile::Mark(s, kLabel);
  Draw(s, target, g.frame_pipeline.get(), width, height, push);
  ++g.made;
  return true;
}

void ForgetTargetLocked(const HostSurface *surface) {
  if (g_depth == surface)
    g_depth = nullptr;
}

}  // namespace renut::gpu::temporal
