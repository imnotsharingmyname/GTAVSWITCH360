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
// clocks (over the console's normal ones where none is set); only the GPU on battery may, up to 614 MHz.

#include "gtav_clocks.h"

#include <rex/cvar.h>
#include <rex/filesystem.h>
#include <rex/logging.h>
#include <rex/platform.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>

REXCVAR_DEFINE_BOOL(gtav_mode_clocks, true, "GTAV",
                    "Each performance mode sets its clocks in this game's Horizon OC profile. false: the player's own "
                    "profile, as it was before");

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
  static constexpr ModeClocks kHighest{"highest", {kOwn, 614, kOwn}, {kOwn, kOwn, kOwn}};
  static constexpr ModeClocks kPerformance{"performance", {kOwn, 614, kOwn}, {kOwn, 998, kOwn}};
  static constexpr ModeClocks kBalanced{"balanced", {1785, 614, kOwn}, {1785, 921, kOwn}};
  static constexpr ModeClocks kSaver{"battery saver", {1581, 460, 1600}, {1581, 614, 1600}};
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
    t[size_t(p * kModules + kCpu)] = std::min(want.cpu, limit(kCpu, normal.cpu));
    t[size_t(p * kModules + kMem)] = std::min(want.mem, limit(kMem, normal.mem));
    const uint32_t gpu = limit(kGpu, normal.gpu);
    t[size_t(p * kModules + kGpu)] = std::min(want.gpu, battery ? std::max(gpu, 614u) : gpu);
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

void Worker() {
  if (!Open()) return;
  Table own{}, now{}, kept_own{}, kept_written{};
  if (!Get(now)) {
    REXLOG_WARN("[clocks] Horizon OC did not give this game's profile: the modes change no clocks");
    return;
  }
  own = ReadKept(kept_own, kept_written) && now == kept_written ? kept_own : now;
  int applied = kNone;
  for (int failures = 0; failures < 5;) {
    std::this_thread::sleep_for(std::chrono::milliseconds(700));  // the menu's row passes over the modes between
    const int mode = g_mode.load();
    if (mode == applied) continue;
    const Table t = mode == kPlayers ? own : For(mode, own);
    // The player's own is on the card before anything is written over it.
    if (t != now && (!Keep(own, t) || !Set(t))) {
      ++failures;
      REXLOG_WARN("[clocks] could not be set (try {})", failures);
      continue;
    }
    now = t;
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
}  // namespace gtav

#else

namespace gtav {
void ClocksForMode(int) {}
}  // namespace gtav

#endif
