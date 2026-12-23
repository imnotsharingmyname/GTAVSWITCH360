#pragma once

namespace gtav {

// The clocks of a performance mode (BlurFrameCapNow's value), once a frame from the game's main thread: it only notes the
// mode; a thread of its own asks Horizon OC. Nothing off the Switch, or without Horizon OC's sysmodule.
void ClocksForMode(int mode);

}  // namespace gtav
