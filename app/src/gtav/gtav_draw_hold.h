#pragma once

#include <cstdint>

// Distant sun shadows and the reflection map drawn less often (gtav_draw_hold.cpp).
namespace gtav::hold {

// Asked at each resolve of a depth target, on the thread that issues them: 0, or bit 31 and a bit for each 640x640 layer
// of the sun shadow target that was not drawn and must keep what the texture has. Once for each shadow pass.
uint32_t ResolveStrips();
void NoteSplit();
void Frame(double frame_ms);  // the main thread, once a frame

}  // namespace gtav::hold
