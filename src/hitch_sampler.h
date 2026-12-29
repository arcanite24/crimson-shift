#pragma once

#include <string>

namespace crimson::hitch {

// Called once per frame on the title/swap thread. On Windows, when
// crimson_hitch_sample_ms > 0 and a frame overruns the threshold, a sampler
// thread logs where that frame's time went by guest function.
void NoteFrame();

#if defined(_WIN32)
std::string LastHitchSummary();
#else
inline std::string LastHitchSummary() { return {}; }
#endif

}  // namespace crimson::hitch
