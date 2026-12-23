// The GPU region's loans to the CPU side. The region (plume_deko3d_region.h) can give newlib only the free range at its
// bottom: ranges freed above a live block stay the GPU's. GTA V's sessions held 200-380 MB there while operator new
// failed with no heap left. While the heap's room is low, C++ allocations take those ranges instead: requests of
// kDirect and more a range each, smaller ones a piece of a slab (o1heap). An empty slab goes back to the region.
//
// Nothing here allocates: the tables are fixed, and the region's map nodes come from malloc itself (GpuRegionRanges),
// never from operator new, so a loan is never entered twice by one thread. tools/test_region_loan.cpp drives it alone.
#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <mutex>

#include <o1heap.h>

namespace plume {

// Region: uintptr_t take(uint64_t bytes, bool urgent) (0: none to spare), bool give(uintptr_t at, uint64_t bytes)
// (false: not now, the range stays lent and is offered again).
template <typename Region>
class RegionLoan {
public:
    static constexpr uint64_t kGrain = 64ull << 10, kDirect = 256ull << 10;
    static constexpr uint64_t kSlab = 4ull << 20, kSlabLeast = 1ull << 20;
    static constexpr uint32_t kMax = 256;

    explicit constexpr RegionLoan(Region r) : region(r) {}

    // Null when the region has nothing to spare. urgent: the heap refused already.
    void *allocate(size_t size, bool urgent) {
        if (!size)
            size = 1;
        if (size > (uint64_t(1) << 32))
            return nullptr;
        std::lock_guard<std::mutex> lock(mutex);
        if (size >= kDirect) {
            const uint64_t span = (uint64_t(size) + kGrain - 1) / kGrain * kGrain;
            const Slab *s = add(span, false, urgent);
            return s ? reinterpret_cast<void *>(s->at) : nullptr;
        }
        for (uint32_t k = 0; k < count; ++k) {
            const uint32_t i = (last + k) % count;
            if (!slabs[i].heap)
                continue;
            if (void *p = o1heapAllocate(slabs[i].heap, size)) {
                last = i;
                return p;
            }
        }
        for (uint64_t bytes = kSlab; bytes >= kSlabLeast; bytes /= 2) {
            if (Slab *s = add(bytes, true, urgent)) {
                last = uint32_t(s - slabs);
                return o1heapAllocate(s->heap, size);
            }
        }
        return nullptr;
    }

    // False: not one of these (the caller frees it). Any address may be asked about.
    bool release(void *p) {
        const uintptr_t at = reinterpret_cast<uintptr_t>(p);
        if (at < low.load(std::memory_order_acquire) || at >= high.load(std::memory_order_acquire))
            return false;
        std::lock_guard<std::mutex> lock(mutex);
        for (uint32_t i = 0; i < count; ++i) {
            Slab &s = slabs[i];
            if (at < s.at || at >= s.at + s.bytes)
                continue;
            if (s.heap)
                o1heapFree(s.heap, p);
            else
                s.dead = true;
            sweep();
            return true;
        }
        return false;
    }

    void figures(uint64_t &bytes, uint32_t &ranges) {
        std::lock_guard<std::mutex> lock(mutex);
        bytes = lent;
        ranges = count;
    }

private:
    struct Slab {
        uintptr_t at = 0;
        uint64_t bytes = 0;
        O1HeapInstance *heap = nullptr;  // null: one direct allocation
        bool dead = false;               // that one was freed, the region has not taken the range yet
    };

    Slab *add(uint64_t bytes, bool heap, bool urgent) {
        if (count == kMax)
            return nullptr;
        const uintptr_t at = region.take(bytes, urgent);
        if (!at)
            return nullptr;
        Slab &s = slabs[count];
        s = Slab{at, bytes, heap ? o1heapInit(reinterpret_cast<void *>(at), size_t(bytes)) : nullptr, false};
        ++count;
        lent += bytes;
        // The bounds only widen: an address outside them was never lent.
        if (at < low.load(std::memory_order_relaxed))
            low.store(at, std::memory_order_release);
        if (at + bytes > high.load(std::memory_order_relaxed))
            high.store(at + bytes, std::memory_order_release);
        return &s;
    }

    void sweep() {
        for (uint32_t i = 0; i < count;) {
            Slab &s = slabs[i];
            const bool empty = s.heap ? o1heapGetDiagnostics(s.heap).allocated == 0 : s.dead;
            if (!empty || !region.give(s.at, s.bytes)) {
                ++i;
                continue;
            }
            lent -= s.bytes;
            s = slabs[--count];
            last = 0;
        }
    }

    Region region;
    std::mutex mutex;
    Slab slabs[kMax]{};
    uint32_t count = 0, last = 0;
    uint64_t lent = 0;
    std::atomic<uintptr_t> low{UINTPTR_MAX}, high{0};
};

}  // namespace plume
