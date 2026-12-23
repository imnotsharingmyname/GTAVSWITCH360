// The leak finder (CMake GTAV_LEAK_FINDER, a diagnostic build): which code holds the heap, and which holds more of it
// every minute. See gtav_leak_finder.cpp.
#pragma once

#include <cstddef>

namespace gtav::leaks {
#if defined(GTAV_LEAK_FINDER)
void Note(void* p, std::size_t bytes);  // a block operator new hands out (its malloc is RawMalloc: not noted twice)
void Forget(void* p);
void* RawMalloc(std::size_t bytes);
void RawFree(void* p);
void Report();  // the log lines, every other memory report
#else
inline void Note(void*, std::size_t) {}
inline void Forget(void*) {}
inline void Report() {}
#endif
}  // namespace gtav::leaks
