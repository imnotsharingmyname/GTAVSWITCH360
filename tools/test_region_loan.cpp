// Host test of the GPU region's loans to operator new (app/thirdparty/plume/plume_region_loan.h).
//   clang -c -O1 -I sdk/include -include rex/o1heap_config.h sdk/thirdparty/o1heap/o1heap/o1heap.c -o o1heap.o  (see its CMake)
//   clang++ -std=c++20 -O1 -g -fsanitize=address,undefined -I app/thirdparty/plume -I sdk/thirdparty/o1heap/o1heap \
//     tools/test_region_loan.cpp o1heap.o -o test_region_loan        (and once with -fsanitize=thread)
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <thread>
#include <vector>

#include "plume_region_loan.h"
#include "plume_deko3d_region.h"

#define CHECK(x) do { if (!(x)) { std::printf("FAILED %s:%d %s\n", __FILE__, __LINE__, #x); std::exit(1); } } while (0)

static constexpr uint64_t MB = 1ull << 20;
static plume::GpuRegionRanges g_region;
static std::mutex g_mutex;
static uintptr_t g_floor;
static bool Lower(uintptr_t low) { return low >= g_floor; }
static bool Raise(uintptr_t) { return true; }

struct Lender {
    uintptr_t take(uint64_t bytes, bool urgent) const {
        std::unique_lock<std::mutex> lock(g_mutex, std::try_to_lock);
        return lock.owns_lock() ? g_region.lend(bytes, 48 * MB, urgent) : 0;
    }
    bool give(uintptr_t at, uint64_t bytes) const {
        std::unique_lock<std::mutex> lock(g_mutex, std::try_to_lock);
        if (!lock.owns_lock())
            return false;
        g_region.release(at, bytes, 32 * MB, 16 * MB, 2 * MB, Raise);
        return true;
    }
};
static plume::RegionLoan<Lender> g_loan{Lender{}};

struct Piece { unsigned char *p; size_t n; unsigned char tag; };
static bool Whole(const Piece &b) {
    for (size_t i = 0; i < b.n; i += b.n > 4096 ? 509 : 1)
        if (b.p[i] != b.tag) return false;
    return b.p[b.n - 1] == b.tag;
}

static void Cpu(unsigned seed, int rounds, bool urgent) {
    std::mt19937_64 rng(seed);
    std::vector<Piece> live;
    for (int i = 0; i < rounds; ++i) {
        if (live.size() < 400 && rng() % 5 < 3) {
            const size_t n = rng() % 50 == 0 ? 200000 + rng() % 1500000 : 1 + rng() % (rng() % 4 ? 2000 : 60000);
            Piece b{static_cast<unsigned char *>(g_loan.allocate(n, urgent && rng() % 8 == 0)), n, (unsigned char)rng()};
            if (!b.p) continue;
            CHECK(reinterpret_cast<uintptr_t>(b.p) % 16 == 0);
            std::memset(b.p, b.tag, n);
            live.push_back(b);
        } else if (!live.empty()) {
            const size_t k = rng() % live.size();
            CHECK(Whole(live[k]));
            CHECK(g_loan.release(live[k].p));
            live[k] = live.back();
            live.pop_back();
        }
    }
    for (const Piece &b : live) { CHECK(Whole(b)); CHECK(g_loan.release(b.p)); }
}

static void Gpu(unsigned seed, int rounds, uint32_t &refused) {
    std::mt19937_64 rng(seed);
    std::vector<Piece> live;
    for (int i = 0; i < rounds; ++i) {
        if (live.size() < 60 && rng() % 2) {
            const uint64_t n = (1 + rng() % (rng() % 4 ? 32 : 160)) << 16;
            uintptr_t at;
            { std::lock_guard<std::mutex> lock(g_mutex); at = g_region.alloc(n, 2 * MB, Lower); }
            if (!at) { ++refused; continue; }
            Piece b{reinterpret_cast<unsigned char *>(at), size_t(n), (unsigned char)rng()};
            std::memset(b.p, b.tag, b.n);
            live.push_back(b);
        } else if (!live.empty()) {
            const size_t k = rng() % live.size();
            CHECK(Whole(live[k]));
            { std::lock_guard<std::mutex> lock(g_mutex);
              g_region.release(reinterpret_cast<uintptr_t>(live[k].p), live[k].n, 32 * MB, 16 * MB, 2 * MB, Raise); }
            live[k] = live.back();
            live.pop_back();
        }
    }
    for (const Piece &b : live) {
        CHECK(Whole(b));
        std::lock_guard<std::mutex> lock(g_mutex);
        g_region.release(reinterpret_cast<uintptr_t>(b.p), b.n, 32 * MB, 16 * MB, 2 * MB, Raise);
    }
}

int main() {
    const uint64_t size = 800 * MB;
    char *store = static_cast<char *>(std::aligned_alloc(65536, size));
    CHECK(store);
    g_floor = reinterpret_cast<uintptr_t>(store);
    g_region.low = g_region.high = g_floor + size;

    // Holes as at the last crash (2026-05-31 03:57): ~760 MB, ~560 used, 34 ranges free, the largest 50 MB, about
    // nothing at the bottom.
    std::vector<std::pair<uintptr_t, uint64_t>> keep, drop;
    for (int i = 0; i < 34; ++i) {
        const uint64_t hole = i == 0 ? 50 * MB : (1 + (i * 7) % 9) * MB - (i % 3) * 65536, block = 16 * MB;
        const uintptr_t a = g_region.alloc(hole, 2 * MB, Lower), b = g_region.alloc(block, 2 * MB, Lower);
        CHECK(a && b);
        drop.push_back({a, hole});
        keep.push_back({b, block});
    }
    for (auto &d : drop) g_region.release(d.first, d.second, 32 * MB, 16 * MB, 2 * MB, Raise);
    const uint64_t freeBefore = g_region.freeBytes(), usedBefore = g_region.used;
    std::printf("holes: %llu MB free in %zu ranges, largest %llu MB, %llu MB at the bottom (all newlib could have)\n",
                freeBefore / MB, g_region.free.size(), g_region.largestFree() / MB, g_region.freeBottom() / MB);
    for (int pass = 0; pass < 2; ++pass) {
        std::vector<void *> got;
        uint64_t bytes = 0;
        std::mt19937_64 rng(7);
        for (;;) {
            const size_t n = 513 + rng() % 6000;
            void *p = g_loan.allocate(n, pass == 1);
            if (!p) break;
            std::memset(p, 0xA5, n);
            got.push_back(p);
            bytes += n;
        }
        std::printf("%s: %llu MB of small allocations had from them; %llu MB left to the GPU, largest %llu MB\n",
                    pass ? "urgent" : "ordinary", bytes / MB, g_region.freeBytes() / MB, g_region.largestFree() / MB);
        CHECK(bytes > 20 * MB);
        if (!pass) CHECK(g_region.freeBytes() >= 48 * MB && g_region.largestFree() >= 49 * MB);
        for (void *p : got) CHECK(g_loan.release(p));
        CHECK(g_region.freeBytes() == freeBefore && g_region.used == usedBefore);
    }
    int outside;
    CHECK(!g_loan.release(&outside) && !g_loan.release(nullptr));
    CHECK(!g_loan.release(reinterpret_cast<void *>(keep[10].first)));

    uint32_t refused = 0;
    std::vector<std::thread> t;
    for (unsigned i = 0; i < 4; ++i) t.emplace_back(Cpu, i + 1, 60000, true);
    t.emplace_back(Gpu, 99, 6000, std::ref(refused));
    for (auto &x : t) x.join();
    // Ranges the lender could not take back while its lock was held go with the next free.
    if (void *p = g_loan.allocate(1000, true)) CHECK(g_loan.release(p));
    uint64_t lent; uint32_t ranges;
    g_loan.figures(lent, ranges);
    CHECK(lent == 0 && ranges == 0 && g_region.used == usedBefore);
    std::printf("threads: everything back; %u GPU blocks refused\nOK\n", refused);
}
