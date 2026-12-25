#include "gtav_thread_roles.h"

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/platform.h>
#include <rex/system/xobject.h>
#include <rex/system/xthread.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#if REX_PLATFORM_SWITCH
#include <pthread.h>
#include <threading_switch.h>
#endif

REXCVAR_DEFINE_BOOL(gtav_thread_roles, true, "GTAV",
                    "Switch priorities by the role the game gives its threads: the main thread "
                    "gtav_thread_main_priority, its render thread (the one running sub_83586920) "
                    "gtav_thread_render_priority, and by the highest priority the game has asked for the others: above "
                    "normal (1-15: its jobs) gtav_thread_job_priority, time critical (16: its audio engine) "
                    "gtav_thread_audio_priority; the rest stay at 0x3B. false: every game thread at 0x3B");
REXCVAR_DEFINE_INT32(gtav_thread_main_priority, 0x39, "GTAV", "Switch priority of the game's main thread")
    .range(0x1C, 0x3B);
REXCVAR_DEFINE_INT32(gtav_thread_job_priority, 0x3A, "GTAV",
                     "Switch priority of the game threads it raises above normal (priority 1 to 15: its jobs)")
    .range(0x1C, 0x3B);
REXCVAR_DEFINE_INT32(gtav_thread_audio_priority, 0x38, "GTAV",
                     "Switch priority of the game threads it asks time critical (priority 16: its audio engine)")
    .range(0x1C, 0x3B);
REXCVAR_DEFINE_INT32(gtav_thread_render_priority, 0x39, "GTAV",
                     "Switch priority of the game's render thread (the one running sub_83586920; the game puts it at "
                     "its main thread's real-time priority at times)")
    .range(0x1C, 0x3B);
REXCVAR_DEFINE_BOOL(gtav_thread_waited_raise, false, "GTAV",
                    "The game threads that run the jobs its main thread polls for (scene jobs sub_835A20E0, scene "
                    "traversal jobs sub_835A0950 and the traversal results they publish, sub_83587E50) get "
                    "gtav_thread_main_priority instead of their role's, from the first such job on")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_INT32(gtav_thread_home, 3, "GTAV",
                     "Core 0 kept for one game thread while it has work, the main thread above every other game thread, "
                     "and the game's audio engine on cores 1-3. 0 off, 1 the main thread, 2 the render thread, 3 all "
                     "three by turns from the second minute on, then the fastest ([thread home])")
    .range(0, 3);

namespace {

constexpr int kBasePriority = 0x3B;
constexpr int32_t kTimeCritical = 16;
constexpr uint32_t kRenderFunction = 0x83586920;

enum class Role : uint8_t { kOther, kMain, kJob, kAudio, kRender };

const char* RoleName(Role role) {
  switch (role) {
    case Role::kMain: return "main";
    case Role::kJob: return "job";
    case Role::kAudio: return "audio";
    case Role::kRender: return "render";
    default: return "other";
  }
}

struct Entry {
  rex::system::object_ref<rex::system::XThread> thread;
  std::string name;
  uint32_t entry = 0;
  uint32_t function = 0;
  unsigned handle = 0;
  int32_t peak = 0;
  Role role = Role::kOther;
  int applied = kBasePriority;
  bool waited = false;
};

std::mutex g_mutex;
std::vector<Entry> g_threads;
std::atomic<bool> g_added{false};

uint32_t Load32(const uint8_t* base, uint32_t address) {
  uint32_t value;
  std::memcpy(&value, base + address, 4);
  return __builtin_bswap32(value);
}

Role RoleOf(bool main_thread, uint32_t function, int32_t peak) {
  if (main_thread) return Role::kMain;
  if (function == kRenderFunction) return Role::kRender;
  if (peak == kTimeCritical) return Role::kAudio;
  if (peak >= 1 && peak < kTimeCritical) return Role::kJob;
  return Role::kOther;
}

int Wanted(Role role, bool waited) {
  if (!REXCVAR_GET(gtav_thread_roles)) return kBasePriority;
  if (waited && (role == Role::kJob || role == Role::kOther))
    return REXCVAR_GET(gtav_thread_main_priority);
  switch (role) {
    case Role::kMain: return REXCVAR_GET(gtav_thread_main_priority);
    case Role::kJob: return REXCVAR_GET(gtav_thread_job_priority);
    case Role::kAudio: return REXCVAR_GET(gtav_thread_audio_priority);
    case Role::kRender: return REXCVAR_GET(gtav_thread_render_priority);
    default: return kBasePriority;
  }
}

bool SetPriority(unsigned handle, int priority) {
#if REX_PLATFORM_SWITCH
  return RexSwitchSetThreadPriorityOf(handle, priority);
#else
  (void)handle;
  (void)priority;
  return true;
#endif
}

// Who has core 0 (gtav_thread_home): 0 nobody, 1 the main thread, 2 the render thread.
std::atomic<int> g_home{0};
constexpr int kHomePriority = 0x37;  // above the audio engine's 0x38

// By the threads' handles: this runs on the game's render thread (sub_827B5878). b1b130a0 set the current thread's cores
// here and so gave core 0 to the render thread.
void SetHome(int home) {
#if REX_PLATFORM_SWITCH
  if (home == g_home.load(std::memory_order_relaxed)) return;
  if (!(RexSwitchProcessCoreMask() & 1u)) return;
  bool main_ok = false, render_ok = false;
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    for (const Entry& e : g_threads) {
      if (!e.thread->is_running()) continue;
      const bool main = e.thread->main_thread(), render = !main && e.function == kRenderFunction;
      if (!main && !render) continue;
      const bool own = home == (main ? 1 : 2);
      const bool ok = RexSwitchSetThreadCoresWithSystemOf(e.handle, own ? 0 : -1, own ? 0x1u : 0xFu);
      (main ? main_ok : render_ok) = ok;
    }
  }
  static int logged = 0;
  if (logged < 3) {
    ++logged;
    REXLOG_INFO("[thread home] core 0 for {}: main thread's cores {}, render thread's {}",
                home == 1 ? "the main thread" : home == 2 ? "the render thread" : "nobody", main_ok ? "set" : "NOT set",
                render_ok ? "set" : "NOT set");
  }
  g_home.store(home, std::memory_order_relaxed);
  g_added.store(true, std::memory_order_release);
#else
  (void)home;
#endif
}

// The three placements by turns of 10 s, the first second of each left out, for four minutes; then the one with the
// shortest frames. Frames over 100 ms (loading, menus) do not count.
void TickHome(std::chrono::steady_clock::time_point now) {
  using namespace std::chrono;
  static const int mode = REXCVAR_GET(gtav_thread_home);
  static const steady_clock::time_point start = now;
  static steady_clock::time_point last = now, turn = now;
  static double ms[3] = {};
  static uint32_t frames[3] = {};
  static int turns = -1;
  const double frame = duration<double, std::milli>(now - last).count();
  last = now;
  constexpr int kTurns = 24;
  static constexpr int kOrder[6] = {1, 2, 0, 0, 2, 1};  // a scene that grows heavier counts the same for all three
  if (mode != 3) {
    SetHome(mode);
    return;
  }
  if (turns >= kTurns || now - start < seconds(90)) return;
  if (turns < 0) {
    turns = 0;
    turn = now;
    SetHome(kOrder[0]);
    return;
  }
  if (frame < 100.0 && now - turn > seconds(1)) {
    const int home = g_home.load(std::memory_order_relaxed);
    ms[home] += frame;
    ++frames[home];
  }
  if (now - turn < seconds(10)) return;
  turn = now;
  if (++turns < kTurns) {
    SetHome(kOrder[turns % 6]);
    return;
  }
  double mean[3];
  int best = 0;
  for (int i = 0; i < 3; ++i) {
    mean[i] = frames[i] ? ms[i] / frames[i] : 1e9;
    if (mean[i] < mean[best]) best = i;
  }
  SetHome(best);
  REXLOG_INFO("[thread home] ms a frame with core 0 for nobody {:.2f} ({} frames), the main thread {:.2f} ({}), the render "
              "thread {:.2f} ({}): {} kept", mean[0], frames[0], mean[1], frames[1], mean[2], frames[2], best);
}

void ApplyRoles() {
  std::lock_guard<std::mutex> lock(g_mutex);
  for (Entry& e : g_threads) {
    if (!e.thread->is_running()) continue;
    e.peak = std::max(e.peak, e.thread->priority());
    const Role role = RoleOf(e.thread->main_thread(), e.function, e.peak);
    if (role != e.role) {
      REXLOG_INFO("[thread-roles] {} (start {:08X}, function {:08X}): role {}, the game's highest priority {}", e.name,
                  e.entry, e.function, RoleName(role), e.peak);
      e.role = role;
    }
    const int want = role == Role::kMain && g_home.load(std::memory_order_relaxed) != 0 && REXCVAR_GET(gtav_thread_roles)
                         ? kHomePriority
                         : Wanted(role, e.waited);
    if (want == e.applied) continue;
    if (SetPriority(e.handle, want)) e.applied = want;
  }
}

}  // namespace

extern "C" void RexAppGuestThreadStarting(uint32_t entry, uint32_t context, uint8_t* base, const char* name,
                                          uint32_t game_cpu) {
  rex::system::XThread* thread = rex::system::XThread::GetCurrentThread();
  if (!thread || !thread->is_guest_thread()) return;
  Entry e;
  e.thread = rex::system::retain_object(thread);
  e.name = name ? name : "";
  e.entry = entry;
  e.function = context ? Load32(base, context) : 0;
  e.peak = thread->priority();
#if REX_PLATFORM_SWITCH
  e.handle = RexSwitchHandleFor(pthread_self());
  // The audio engine never waits behind the main thread on core 0 (gtav_thread_home).
  if (REXCVAR_GET(gtav_thread_home) != 0 && e.peak == kTimeCritical && (RexSwitchProcessCoreMask() & 0xEu))
    RexSwitchSetCurrentThreadCoresWithSystem(-1, 0xEu);
#endif
  REXLOG_INFO("[thread-roles] {} starts at {:08X}: context {:08X}, its first words {:08X} {:08X}, processor {}, the "
              "game's priority {}{}",
              e.name, entry, context, e.function, context ? Load32(base, context + 4) : 0, game_cpu, e.peak,
              thread->main_thread() ? ", main thread" : "");
  std::lock_guard<std::mutex> lock(g_mutex);
  g_threads.push_back(std::move(e));
  g_added.store(true, std::memory_order_release);
}

namespace gtav {

void NoteWaitedThread() {
  static const bool on = REXCVAR_GET(gtav_thread_waited_raise);
  thread_local bool noted = false;
  if (!on || noted) return;
  noted = true;
  const rex::system::XThread* thread = rex::system::XThread::GetCurrentThread();
  std::lock_guard<std::mutex> lock(g_mutex);
  for (Entry& e : g_threads) {
    if (e.thread.get() != thread || e.waited) continue;
    e.waited = true;
    REXLOG_INFO("[thread-roles] {} runs jobs the main thread polls for: role {}, priority {:#x} (gtav_thread_waited_raise)",
                e.name, RoleName(e.role), Wanted(e.role, true));
  }
  g_added.store(true, std::memory_order_release);
}

void TickThreadRoles() {
  using clock = std::chrono::steady_clock;
  static clock::time_point next_scan{};

  const clock::time_point now = clock::now();
  TickHome(now);
  const bool added = g_added.exchange(false, std::memory_order_acq_rel);
  if (!added && now < next_scan) return;
  next_scan = now + std::chrono::milliseconds(500);
  ApplyRoles();
}

}  // namespace gtav
