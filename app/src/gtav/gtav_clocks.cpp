// GTAVSWITCH360 (2026-12-23, the user: "configure settings ... in game like in setting performance should change like
// clocks"): each performance mode has its clocks, through Horizon OC's sysmodule (hoc:clk, API 2; the same commands and sizes in its
// sources from 2.4.1 to 2.6.2).
//
// This game's own profile is written there (command 6, SetProfiles), not the override (command 8): an override has no owner
// and stays for every other game when this one is closed from the HOME menu; a profile is used while this game runs only.
// Horizon OC keeps its own limits over it: on a Switch Lite's battery the GPU stops at 614 or 768 MHz by its undervolt.
//
// The player's own profile is kept in gtav_clocks_own.ini next to the executable, before the first change, and is put back
// when "Clock speeds" is set to the player's own. A profile that is neither that nor the last one written here was changed in
// Horizon OC's overlay since: it becomes the player's own. No mode goes over the player's own CPU, memory and charging GPU
// clocks (over the console's normal ones where none is set); only the GPU on battery may, up to 768 MHz asked for: Horizon
// OC holds it to 614 at undervolt levels 0 to 2 and to 768 at 3 and 4.
//
// GTAVSWITCH360 (2026-12-24, the user: "automatically reduce CPU frequency when GPU-bound and GPU frequency when
// CPU-bound"): inside a mode, gtav_clock_balance takes off the clock that is not needed, from Horizon OC's own figures
// (command 2, the part of its answer that it promises not to change). One step down after 6 s of room, at most every 12 s,
// and for good only if the frame rate stays; up at once when the load needs it. Its load governor is not used: it goes by
// the highest clock of the table, so at 614 MHz it would only act under a third of load.

#include "gtav_clocks.h"

#include "gtav_high_fps.h"
#include "renut_engine/perf/frame_stats.h"

#include <rex/cvar.h>
#include <rex/filesystem.h>
#include <rex/logging.h>
#include <rex/platform.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <fmt/format.h>
#include <string>
#include <thread>

REXCVAR_DEFINE_BOOL(gtav_mode_clocks, true, "GTAV",
                    "Each performance mode sets its clocks in this game's Horizon OC profile. false: the player's own "
                    "profile, as it was before");

REXCVAR_DEFINE_BOOL(gtav_clock_balance, true, "GTAV",
                    "With gtav_mode_clocks: the CPU's clock goes down while the GPU is the limit and the other way round, "
                    "never at the cost of the frame rate");

#if REX_PLATFORM_SWITCH

#include <switch.h>

namespace {

enum { kCpu, kGpu, kMem, kModules = 5 };                                  // and the governor and the display: left alone
enum { kBattery = 0, kChargingUsb = 2, kChargingOfficial = 3, kProfiles = 5 };
using Table = std::array<uint32_t, kProfiles * kModules>;  // MHz; 0: not set

struct SetProfilesArgs {
  uint64_t tid;
  uint32_t mhz[kProfiles * kModules];
};
static_assert(sizeof(SetProfilesArgs) == 112);

struct Clocks {
  uint32_t cpu, gpu, mem;
};
struct ModeClocks {
  const char* name;
  Clocks battery, charging;
};
constexpr uint32_t kOwn = 9999;  // as high as the player's own

// Measured on the user's Switch Lite, 2026-12-23: the GPU needs about 29 ms a frame at 460 MHz and 19 at 1152; the CPU, at
// 1963 MHz with all four cores, about 27. So 614 and 998 MHz are enough for what the CPU can give, and 40 fps needs 921.
const ModeClocks& Of(int mode) {
  static constexpr ModeClocks kHighest{"performance", {kOwn, 768, kOwn}, {kOwn, kOwn, kOwn}};
  static constexpr ModeClocks kPerformance{"auto", {kOwn, 768, kOwn}, {kOwn, 998, kOwn}};
  static constexpr ModeClocks kBalanced{"balanced", {1581, 537, kOwn}, {1785, 844, kOwn}};
  static constexpr ModeClocks kSaver{"battery", {1326, 460, 1600}, {1581, 614, 1600}};
  return mode == -3 ? kPerformance : mode == -4 ? kSaver : mode == -5 ? kBalanced : kHighest;
}

Table For(int mode, const Table& own) {
  constexpr Clocks kNormalBattery{1785, 460, 1600}, kNormalCharging{1785, 768, 1600};
  Table t = own;
  for (int p : {int(kBattery), int(kChargingUsb), int(kChargingOfficial)}) {
    const bool battery = p == kBattery;
    const Clocks& want = battery ? Of(mode).battery : Of(mode).charging;
    const Clocks& normal = battery ? kNormalBattery : kNormalCharging;
    const auto limit = [&](int module, uint32_t otherwise) {
      const uint32_t v = own[size_t(p * kModules + module)];
      return v ? v : otherwise;
    };
    uint32_t cpu = limit(kCpu, normal.cpu);
    // Performance on battery (2026-12-24, the user: "happy to use overclocking while running on battery"): the player's
    // CPU clock for the charger too; gtav_clock_balance takes it down again where the GPU is the limit.
    if (battery && mode == -6) cpu = std::max(cpu, own[size_t(kChargingUsb * kModules + kCpu)]);
    t[size_t(p * kModules + kCpu)] = std::min(want.cpu, cpu);
    t[size_t(p * kModules + kMem)] = std::min(want.mem, limit(kMem, normal.mem));
    const uint32_t gpu = limit(kGpu, normal.gpu);
    t[size_t(p * kModules + kGpu)] = std::min(want.gpu, battery ? std::max(gpu, 768u) : gpu);
  }
  return t;
}

Service g_service{};
uint64_t g_tid = 0;

// sm command 65100 (Atmosphere): asking for a service that is not there would wait forever (switch_sysclk.cpp).
bool HasService(const char* name) {
  const SmServiceName encoded = smEncodeName(name);
  bool has = false;
  if (hosversionAtLeast(12, 0, 0)) {
    TipcService* sm = smGetServiceSessionTipc();
    return sm && R_SUCCEEDED(tipcDispatchInOut(sm, 65100, encoded, has)) && has;
  }
  Service* sm = smGetServiceSession();
  return sm && R_SUCCEEDED(serviceDispatchInOut(sm, 65100, encoded, has)) && has;
}

bool Open() {
  if (!HasService("hoc:clk")) {
    REXLOG_INFO("[clocks] no Horizon OC: the modes change no clocks");
    return false;
  }
  uint32_t api = 0;
  if (R_FAILED(smGetService(&g_service, "hoc:clk")) || R_FAILED(serviceDispatchOut(&g_service, 0, api)) || api != 2) {
    REXLOG_WARN("[clocks] Horizon OC's interface is version {}, not 2: the modes change no clocks", api);
    return false;
  }
  char version[64] = {};
  serviceDispatch(&g_service, 1, .buffer_attrs = {SfBufferAttr_HipcMapAlias | SfBufferAttr_Out},
                  .buffers = {{version, sizeof(version) - 1}});
  REXLOG_INFO("[clocks] Horizon OC {}", version);
  svcGetInfo(&g_tid, InfoType_ProgramId, CUR_PROCESS_HANDLE, 0);
  return g_tid != 0;
}

bool Get(Table& t) {
  return R_SUCCEEDED(serviceDispatchIn(&g_service, 5, g_tid,
                                       .buffer_attrs = {SfBufferAttr_HipcMapAlias | SfBufferAttr_Out},
                                       .buffers = {{t.data(), sizeof(t)}}));
}
bool Set(const Table& t) {
  SetProfilesArgs args{};
  args.tid = g_tid;
  std::copy(t.begin(), t.end(), args.mhz);
  return R_SUCCEEDED(serviceDispatchIn(&g_service, 6, args));
}

std::filesystem::path Path() { return rex::filesystem::GetExecutableFolder() / "gtav_clocks_own.ini"; }

bool ReadKept(Table& own, Table& written) {
  std::ifstream in(Path());
  std::string name;
  for (Table* t : {&own, &written}) {
    if (!(in >> name)) return false;
    for (uint32_t& v : *t)
      if (!(in >> v) || v > 4000) return false;
  }
  return true;
}
bool Keep(const Table& own, const Table& written) {
  std::ofstream out(Path(), std::ios::trunc);
  const auto line = [&](const char* name, const Table& t) {
    out << name;
    for (uint32_t v : t) out << ' ' << v;
    out << '\n';
  };
  line("own", own);
  line("written", written);
  out.flush();
  return out.good();
}

constexpr int kNone = -1000, kPlayers = -1001;
std::atomic<int> g_mode{kNone};
std::atomic<uint32_t> g_frames{0}, g_frames_us{0};  // since the worker last looked, without loads

// HocClkContext (0x500 bytes): its "stable struct", the same from 2.4.1 to 2.6.2.
struct Status {
  uint32_t set_hz[5], real_hz[5], override_hz[5];
  int32_t temps[11];      // millidegrees; 0 the SoC
  int32_t power_mw[2];    // now, on average; the battery's
  uint32_t load[10];      // tenths of a percent; 2 the GPU, 3 the busiest core
  uint32_t voltages[7];
  uint32_t filler;
  uint64_t title;
  uint32_t profile;
};
static_assert(offsetof(Status, title) == 184 && offsetof(Status, profile) == 192);
constexpr int kGpuLoad = 2, kCpuLoad = 3, kCpuVolt = 2, kGpuVolt = 3;

bool Read(Status& out) {
  alignas(8) static uint8_t bytes[0x500];
  if (R_FAILED(serviceDispatch(&g_service, 2, .buffer_attrs = {SfBufferAttr_HipcAutoSelect | SfBufferAttr_Out},
                               .buffers = {{bytes, sizeof(bytes)}})))
    return false;
  std::memcpy(&out, bytes, sizeof(out));
  static bool told = false;  // how good this chip is: a higher speedo needs less voltage (2.6.2's place for it)
  if (!told) {
    told = true;
    uint16_t speedo[3] = {};
    std::memcpy(speedo, bytes + 380, sizeof(speedo));
    REXLOG_INFO("[clocks] speedo CPU {} GPU {} SoC {}", speedo[0], speedo[1], speedo[2]);
  }
  return out.profile < kProfiles && out.real_hz[kCpu] > 100000000u && out.real_hz[kGpu] > 50000000u;
}

// How many steps each clock is under its mode's.
struct Cuts {
  int cpu = 0, gpu = 0;
  bool operator==(const Cuts&) const = default;
};
constexpr uint32_t kCpuSteps[] = {1020, 1122, 1224, 1326, 1428, 1581, 1683, 1785, 1887, 1963, 2091};
constexpr uint32_t kGpuSteps[] = {307, 384, 460, 537, 614, 691, 768, 844, 921, 998, 1075, 1152};

template <size_t N>
uint32_t Under(const uint32_t (&steps)[N], uint32_t mhz, int cut, uint32_t floor) {
  if (cut <= 0 || mhz <= floor) return mhz;
  int i = int(N) - 1;
  while (i > 0 && steps[i] >= mhz) --i;  // the first step under it
  return std::max(steps[std::max(i - (cut - 1), 0)], floor);
}

struct Balance {
  using Clock = std::chrono::steady_clock;
  Cuts cuts;
  uint32_t profile = 99;
  Clock::time_point changed = Clock::now(), cpu_room = changed, gpu_room = changed, tried = changed, rest = changed;
  bool trying = false;
  Cuts before;
  double fps_before = 0, fps = 0;
  bool hot = false;
  // One line a minute.
  double sum_cpu_v = 0, sum_gpu_v = 0;
  double sum_ms = 0, sum_mw = 0, sum_cpu = 0, sum_gpu = 0, sum_cpu_mhz = 0, sum_gpu_mhz = 0;
  uint32_t sum_frames = 0, looks = 0;
  int32_t hottest = 0;

  static double Since(Clock::time_point t, Clock::time_point now) { return std::chrono::duration<double>(now - t).count(); }

  // The caller's look at the console, about every 0.7 s.
  void Look(const Status& st, int mode, const Table& t) {
    const auto now = Clock::now();
    const uint32_t frames = g_frames.exchange(0), us = g_frames_us.exchange(0);
    const bool playing = frames >= 8 && us > 0 && renut::frame_stats::Get().gpu_ms > 8.0;
    if (playing) {
      const double f = 1e6 * frames / us;
      fps = fps > 0 ? fps * 0.7 + f * 0.3 : f;
      sum_frames += frames, sum_ms += us / 1000.0;
      ++looks;
      sum_cpu_v += st.voltages[kCpuVolt], sum_gpu_v += st.voltages[kGpuVolt];
      sum_mw += st.power_mw[0], sum_cpu += st.load[kCpuLoad] / 10.0, sum_gpu += st.load[kGpuLoad] / 10.0;
      sum_cpu_mhz += st.real_hz[kCpu] / 1e6, sum_gpu_mhz += st.real_hz[kGpu] / 1e6;
      hottest = std::max(hottest, st.temps[0]);
    }
    if (sum_ms > 60000) {
      const double rate = 1000.0 * sum_frames / sum_ms, watts = sum_mw / looks / 1000.0;
      REXLOG_INFO("[power] {:.1f} real fps, battery {:+.2f} W{}, CPU {:.0f} MHz (busiest core {:.0f} %), GPU {:.0f} MHz "
                  "({:.0f} %), SoC up to {:.1f} C, voltages CPU {:.0f} GPU {:.0f}; {} CPU and {} GPU steps under the mode's",
                  rate, watts, st.profile == kBattery && std::abs(watts) > 0.5 ? fmt::format(" = {:.2f} fps a watt", rate / std::abs(watts)) : "",
                  sum_cpu_mhz / looks, sum_cpu / looks, sum_gpu_mhz / looks, sum_gpu / looks, hottest / 1000.0, sum_cpu_v / looks, sum_gpu_v / looks, cuts.cpu, cuts.gpu);
      sum_cpu_v = sum_gpu_v = 0;
      sum_ms = sum_mw = sum_cpu = sum_gpu = sum_cpu_mhz = sum_gpu_mhz = 0;
      sum_frames = looks = 0, hottest = 0;
    }
    if (st.profile != profile) Reset(st.profile, now);
    static const bool on = REXCVAR_GET(gtav_clock_balance);
    if (on && mode != kPlayers) Decide(st, mode, t, now, playing);
  }

  void Reset(uint32_t p, Clock::time_point now) {
    profile = p, cuts = {}, trying = false, hot = false, fps = 0;
    changed = cpu_room = gpu_room = rest = now;
  }

  void Decide(const Status& st, int mode, const Table& t, Clock::time_point now, bool playing) {
    // Hot for its case: a GPU step off until it has cooled. Horizon's and Horizon OC's own limits stay as they are.
    if (!hot && st.temps[0] > 78000) {
      hot = true;
      REXLOG_INFO("[clocks] SoC at {:.1f} C: the GPU a step lower", st.temps[0] / 1000.0);
    }
    if (hot && st.temps[0] < 70000) hot = false;
    if (!playing) {  // a menu or a load: the mode's full clocks, so that loads are short
      cuts = {}, trying = false;
      cpu_room = gpu_room = changed = now;
      return;
    }
    const double cpu_load = st.load[kCpuLoad] / 1000.0, gpu_load = st.load[kGpuLoad] / 1000.0;
    // Too little: all of it back at once.
    const Cuts was = cuts;
    if (cuts.cpu && cpu_load > 0.94) cuts.cpu = 0;
    if (cuts.gpu && gpu_load > 0.96) cuts.gpu = 0;
    if (!(cuts == was)) {
      trying = false, changed = cpu_room = gpu_room = now;
      rest = now + std::chrono::seconds(20);
      return;
    }
    if (trying) {  // the last step stays only if the frame rate does
      if (Since(tried, now) < 6.0) return;
      trying = false;
      if (fps < fps_before * 0.97) {
        cuts = before;
        rest = now + std::chrono::seconds(60);
        REXLOG_INFO("[clocks] back up: {:.1f} fps, {:.1f} before the step down", fps, fps_before);
      }
      changed = cpu_room = gpu_room = now;
      return;
    }
    const uint32_t cpu = std::min(t[size_t(st.profile * kModules + kCpu)], uint32_t(st.real_hz[kCpu] / 1000000u));
    const uint32_t gpu = std::min(t[size_t(st.profile * kModules + kGpu)], uint32_t(st.real_hz[kGpu] / 1000000u));
    const uint32_t cpu_next = Under(kCpuSteps, cpu, 1, CpuFloor(mode)), gpu_next = Under(kGpuSteps, gpu, 1, GpuFloor(mode));
    // The load it would have a step lower.
    if (cpu_next + 25 >= cpu || cpu_load * cpu / cpu_next > 0.86) cpu_room = now;
    // And the dynamic resolution must not go down for it.
    const int budget_us = gtav::g_gpu_budget_us.load(std::memory_order_relaxed);
    const double gpu_ms = renut::frame_stats::Get().gpu_ms * gpu / gpu_next;
    if (gpu_next + 25 >= gpu || gpu_load * gpu / gpu_next > 0.88 || gpu_ms > 0.9 * (budget_us ? budget_us / 1000.0 : 26.0))
      gpu_room = now;
    if (now < rest || Since(changed, now) < 12.0) return;
    // The GPU first: it takes more of the battery.
    const bool gpu_down = Since(gpu_room, now) > 9.0, cpu_down = !gpu_down && Since(cpu_room, now) > 6.0;
    if (!gpu_down && !cpu_down) return;
    before = cuts, fps_before = fps;
    // Horizon OC may hold the clock under what was asked for: the step starts from the real one.
    if (gpu_down)
      while (cuts.gpu < 11 && Under(kGpuSteps, Mode(mode, kGpu), ++cuts.gpu, GpuFloor(mode)) > gpu_next) {}
    if (cpu_down)
      while (cuts.cpu < 10 && Under(kCpuSteps, Mode(mode, kCpu), ++cuts.cpu, CpuFloor(mode)) > cpu_next) {}
    trying = true, tried = changed = now;
  }

  static uint32_t CpuFloor(int mode) { return mode == -4 ? 1020 : 1224; }
  static uint32_t GpuFloor(int mode) { return mode == -4 ? 307 : 460; }
  const Table* mode_table = nullptr;
  uint32_t Mode(int, int module) const { return (*mode_table)[size_t(profile * kModules + module)]; }

  void Apply(int mode, Table& t) const {
    if (mode == kPlayers || profile >= kProfiles) return;
    uint32_t& cpu = t[size_t(profile * kModules + kCpu)];
    uint32_t& gpu = t[size_t(profile * kModules + kGpu)];
    if (cpu) cpu = Under(kCpuSteps, cpu, cuts.cpu, CpuFloor(mode));
    if (gpu) gpu = Under(kGpuSteps, gpu, cuts.gpu + (hot ? 1 : 0), GpuFloor(mode));
  }
};

void Worker() {
  if (!Open()) return;
  Table own{}, now{}, kept_own{}, kept_written{};
  if (!Get(now)) {
    REXLOG_WARN("[clocks] Horizon OC did not give this game's profile: the modes change no clocks");
    return;
  }
  own = ReadKept(kept_own, kept_written) && now == kept_written ? kept_own : now;
  int applied = kNone;
  Balance balance;
  uint32_t steps_logged = 0;
  for (int failures = 0; failures < 5;) {
    std::this_thread::sleep_for(std::chrono::milliseconds(700));  // the menu's row passes over the modes between
    const int mode = g_mode.load();
    if (mode == kNone) continue;
    const bool changed = mode != applied;
    const Table full = mode == kPlayers ? own : For(mode, own);
    Table t = full;
    if (changed) balance.Reset(99, Balance::Clock::now());
    balance.mode_table = &full;
    if (Status st; Read(st)) {
      if (balance.profile == 99) balance.profile = st.profile;
      // What is asked for now, for the balance's next step.
      const Cuts was = balance.cuts;
      balance.Look(st, mode, changed ? full : now);
      t = full;
      balance.Apply(mode, t);
      if (!(balance.cuts == was) && steps_logged++ < 200)
        REXLOG_INFO("[clocks] {:.1f} fps, busiest core {:.0f} %, GPU {:.0f} %: CPU {} GPU {} MHz", balance.fps,
                    st.load[kCpuLoad] / 10.0, st.load[kGpuLoad] / 10.0, t[size_t(st.profile * kModules + kCpu)],
                    t[size_t(st.profile * kModules + kGpu)]);
    }
    if (t == now) {
      applied = mode;
      continue;
    }
    // The player's own is on the card before anything is written over it.
    if (!Keep(own, t) || !Set(t)) {
      ++failures;
      REXLOG_WARN("[clocks] could not be set (try {})", failures);
      continue;
    }
    now = t;
    if (!changed) continue;
    applied = mode;
    REXLOG_INFO("[clocks] {}: on battery CPU {} GPU {} memory {}, charging CPU {} GPU {} memory {} MHz (Horizon OC's limits "
                "over them)",
                mode == kPlayers ? "the player's own" : Of(mode).name, t[kCpu], t[kGpu], t[kMem],
                t[kChargingOfficial * kModules + kCpu], t[kChargingOfficial * kModules + kGpu],
                t[kChargingOfficial * kModules + kMem]);
  }
}

}  // namespace

namespace gtav {
void ClocksForMode(int mode) {
  // Kept for good and never joined: detach() closes the game on Horizon, and the game ends with _Exit.
  static std::thread* const worker = new std::thread(Worker);
  (void)worker;
  const int want = REXCVAR_GET(gtav_mode_clocks) ? mode : kPlayers;
  g_mode.store(want, std::memory_order_relaxed);
}
void ClocksFrame(double ms) {
  if (ms <= 0 || ms >= 250) return;
  g_frames.fetch_add(1, std::memory_order_relaxed);
  g_frames_us.fetch_add(uint32_t(ms * 1000.0), std::memory_order_relaxed);
}
}  // namespace gtav

#else

namespace gtav {
void ClocksForMode(int) {}
void ClocksFrame(double) {}
}  // namespace gtav

#endif
