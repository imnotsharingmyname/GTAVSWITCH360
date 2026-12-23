#pragma once

#include <atomic>
#include <cstdint>

namespace gtav {

// 0: no override; else the frame cap that Auto or the comparison wants now (katamari_keys.cpp renutFrameLimit).
extern std::atomic<int> g_cap_now;
// Frame generation held off (lsfg_present.cpp Planned): above 30 real fps x2 would not fit a 60 Hz display.
extern std::atomic<bool> g_lsfg_hold_off;
// The GPU budget of the dynamic resolution while the cap is above 30, in microseconds; 0: the player's.
extern std::atomic<int> g_gpu_budget_us;

// 1: the player's detail; 0: the lightest that the automatic detail goes to (gtav_density.cpp).
extern std::atomic<float> g_detail;

int SafeCap(int fps);                 // keeps a cap out of the band where the game's vehicles are too fast
void NoteLimiterWait(double ms);      // renutFrameLimit, once a frame
void NoteGameLimiter(double ms);      // the time in the game's own limiter
void BeforeGameLimiter(uint8_t* base);  // the game's main thread, once a frame

}  // namespace gtav
