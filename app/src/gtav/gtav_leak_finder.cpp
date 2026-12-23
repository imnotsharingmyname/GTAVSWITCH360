// The leak finder (CMake GTAV_LEAK_FINDER). GTA V's heap grows by 20-30 MB a minute until operator new fails, and no
// figure of the memory report grows with it. malloc and its kin are wrapped at the link and operator new notes its own
// blocks: every block of kBig and more, and one in kOneIn of the smaller ones, chosen by address so that free knows
// without a lookup whether a block was noted. Each is counted under the callers that asked for it (the frame pointer's
// chain), and the log names the callers that hold most and those that grew most since the first report after
// kSettleReports. tools/leak_sites.py turns the lines into function names with the build's ELF.
//
// Fixed tables, one lock, no allocation: it runs inside malloc's callers. Built without LTO (app/CMakeLists.txt), so
// the linker's --wrap sees the calls.
#if defined(GTAV_LEAK_FINDER) && defined(__SWITCH__)
#include "gtav_leak_finder.h"

#include <switch.h>

#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include <rex/logging.h>

extern "C" {
extern char _start;
void* __real_malloc(size_t);
void* __real_calloc(size_t, size_t);
void* __real_realloc(void*, size_t);
void* __real_memalign(size_t, size_t);
void* __real_aligned_alloc(size_t, size_t);
int __real_posix_memalign(void**, size_t, size_t);
void __real_free(void*);
}

namespace {

constexpr uint32_t kOneIn = 32, kBlocks = 1u << 17, kSites = 1u << 13, kDepth = 10;
constexpr size_t kBig = 64 * 1024;
constexpr uint32_t kSettleReports = 3;

struct Block {
  uintptr_t at;  // 0: never used; 1: freed
  uint64_t bytes : 47, big : 1, site : 16;
};
struct Site {
  uint64_t key;
  uint32_t ra[kDepth];  // image offsets
  int64_t bytes, blocks, base;
};

Mutex g_lock;
Block g_blocks[kBlocks];
Site g_sites[kSites];
uint32_t g_live, g_lost, g_reports;

inline uint32_t Mix(uintptr_t p) {
  uint64_t h = (uint64_t(p) >> 4) * 0x9E3779B97F4A7C15ull;
  return uint32_t(h >> 32);
}
inline bool Sampled(uintptr_t p) { return Mix(p) % kOneIn == 0; }

// The callers above this file's functions, by the frame pointer's chain inside the thread's own stack.
[[gnu::always_inline]] inline uint32_t Callers(uint32_t (&ra)[kDepth]) {
  std::memset(ra, 0, sizeof(ra));
  const Thread* const t = threadGetSelf();
  if (!t || !t->stack_mirror) return 0;
  const uintptr_t top = reinterpret_cast<uintptr_t>(t->stack_mirror) + t->stack_sz;
  uintptr_t fp = reinterpret_cast<uintptr_t>(__builtin_frame_address(0));
  const uintptr_t image = reinterpret_cast<uintptr_t>(&_start);
  uint32_t n = 0;
  while (n < kDepth && !(fp & 15) && fp + 16 <= top) {
    const uintptr_t next = reinterpret_cast<const uintptr_t*>(fp)[0], lr = reinterpret_cast<const uintptr_t*>(fp)[1];
    if (lr < image || lr - image > 0xFFFFFFFFull) break;
    ra[n++] = uint32_t(lr - image);
    if (next <= fp) break;
    fp = next;
  }
  return n;
}

uint32_t SiteOf(const uint32_t (&ra)[kDepth]) {
  uint64_t key = 1469598103934665603ull;
  for (uint32_t r : ra) key = (key ^ r) * 1099511628211ull;
  if (!key) key = 1;
  uint32_t i = uint32_t(key >> 40) % kSites;
  for (uint32_t k = 0; k < 64; ++k, i = (i + 1) % kSites) {
    if (g_sites[i].key == key) return i;
    if (!g_sites[i].key) {
      g_sites[i].key = key;
      std::memcpy(g_sites[i].ra, ra, sizeof(ra));
      return i;
    }
  }
  return UINT32_MAX;
}

[[gnu::noinline]] void Add(uintptr_t p, size_t bytes, bool big) {
  uint32_t ra[kDepth];
  Callers(ra);
  mutexLock(&g_lock);
  const uint32_t site = SiteOf(ra);
  bool kept = false;
  if (site != UINT32_MAX) {
    uint32_t i = Mix(p) / kOneIn % kBlocks;
    for (uint32_t k = 0; k < 256; ++k, i = (i + 1) % kBlocks) {
      if (g_blocks[i].at > 1) continue;
      g_blocks[i].at = p;
      g_blocks[i].bytes = bytes;
      g_blocks[i].big = big;
      g_blocks[i].site = site;
      g_sites[site].bytes += int64_t(big ? bytes : bytes * kOneIn);
      g_sites[site].blocks += big ? 1 : kOneIn;
      ++g_live;
      kept = true;
      break;
    }
  }
  if (!kept) ++g_lost;
  mutexUnlock(&g_lock);
}

[[gnu::noinline]] void Remove(uintptr_t p) {
  mutexLock(&g_lock);
  uint32_t i = Mix(p) / kOneIn % kBlocks;
  for (uint32_t k = 0; k < 256 && g_blocks[i].at; ++k, i = (i + 1) % kBlocks) {
    if (g_blocks[i].at != p) continue;
    Site& s = g_sites[g_blocks[i].site];
    const bool big = g_blocks[i].big;
    s.bytes -= int64_t(big ? g_blocks[i].bytes : g_blocks[i].bytes * kOneIn);
    s.blocks -= big ? 1 : kOneIn;
    g_blocks[i].at = 1;
    --g_live;
    break;
  }
  mutexUnlock(&g_lock);
}

// A big block is not sampled by address, so free looks for every address malloc aligned like one: newlib puts nothing
// of kBig and more anywhere special, hence a small filter of the big blocks' addresses.
uint8_t g_big_filter[1u << 16];
inline uint8_t& BigCell(uintptr_t p) { return g_big_filter[Mix(p) >> 16]; }

inline void NoteIn(void* p, size_t bytes) {
  if (!p) return;
  const uintptr_t at = reinterpret_cast<uintptr_t>(p);
  if (bytes >= kBig) {
    __atomic_store_n(&BigCell(at), uint8_t(1), __ATOMIC_RELAXED);
    Add(at, bytes, true);
  } else if (Sampled(at)) {
    Add(at, bytes, false);
  }
}
inline void ForgetIn(void* p) {
  const uintptr_t at = reinterpret_cast<uintptr_t>(p);
  if (p && (Sampled(at) || __atomic_load_n(&BigCell(at), __ATOMIC_RELAXED))) Remove(at);
}

void Line(const char* what, const Site& s, int64_t grown) {
  char at[kDepth * 10 + 1] = "";
  size_t n = 0;
  for (uint32_t r : s.ra)
    if (r) n += size_t(std::snprintf(at + n, sizeof(at) - n, " %x", r));
  REXLOG_INFO("[leaks] {} {:.1f} MB in {} blocks, {:+.1f} MB:{}", what, double(s.bytes) / 1048576.0, s.blocks,
              double(grown) / 1048576.0, at);
}

}  // namespace

namespace gtav::leaks {

void Note(void* p, std::size_t bytes) { NoteIn(p, bytes); }
void Forget(void* p) { ForgetIn(p); }
void* RawMalloc(std::size_t bytes) { return __real_malloc(bytes); }
void RawFree(void* p) { __real_free(p); }

void Report() {
  if (g_reports++ % 2) return;
  constexpr uint32_t kShown = 14;
  static Site held[kShown], grew[kShown];
  uint32_t nh = 0, ng = 0;
  int64_t total = 0;
  mutexLock(&g_lock);
  const bool settle = g_reports <= kSettleReports;
  const auto put = [](Site* list, uint32_t& n, const Site& s, auto&& value) {
    uint32_t i = n < kShown ? n++ : kShown;
    if (i == kShown) {
      if (value(list[kShown - 1]) >= value(s)) return;
      i = kShown - 1;
    }
    for (; i && value(list[i - 1]) < value(s); --i) list[i] = list[i - 1];
    list[i] = s;
  };
  for (Site& s : g_sites) {
    if (!s.key) continue;
    if (settle) s.base = s.bytes;
    total += s.bytes;
    put(held, nh, s, [](const Site& x) { return x.bytes; });
    put(grew, ng, s, [](const Site& x) { return x.bytes - x.base; });
  }
  const uint32_t live = g_live, lost = g_lost;
  mutexUnlock(&g_lock);
  REXLOG_INFO("[leaks] about {:.0f} MB live ({} blocks noted, 1 in {} under {} KB; {} not noted: tables full)",
              double(total) / 1048576.0, live, kOneIn, kBig >> 10, lost);
  for (uint32_t i = 0; i < nh; ++i) Line("holds", held[i], held[i].bytes - held[i].base);
  if (!settle)
    for (uint32_t i = 0; i < ng && grew[i].bytes - grew[i].base > (1 << 20); ++i)
      Line("grew to", grew[i], grew[i].bytes - grew[i].base);
}

}  // namespace gtav::leaks

extern "C" {
void* __wrap_malloc(size_t n) {
  void* p = __real_malloc(n);
  NoteIn(p, n);
  return p;
}
void* __wrap_calloc(size_t a, size_t b) {
  void* p = __real_calloc(a, b);
  NoteIn(p, a * b);
  return p;
}
void* __wrap_realloc(void* old, size_t n) {
  // Forgotten first: once realloc has let the old block go another thread may be given its address. A refusal leaves
  // the old block uncounted, which only a diagnostic build sees.
  ForgetIn(old);
  void* p = __real_realloc(old, n);
  if (n) NoteIn(p, n);
  return p;
}
void* __wrap_memalign(size_t align, size_t n) {
  void* p = __real_memalign(align, n);
  NoteIn(p, n);
  return p;
}
void* __wrap_aligned_alloc(size_t align, size_t n) {
  void* p = __real_aligned_alloc(align, n);
  NoteIn(p, n);
  return p;
}
int __wrap_posix_memalign(void** out, size_t align, size_t n) {
  return __real_posix_memalign(out, align, n);  // newlib's calls memalign, which is wrapped: noted there, once
}
void __wrap_free(void* p) {
  ForgetIn(p);
  __real_free(p);
}
}
#endif
