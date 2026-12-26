// Crimson Shift - Active UI4 screen-name reader & transition logger (FM4 TU4)
//
// Reads CUserInterface4 (0x82DC380C) screen-layer stacks directly from guest
// memory (verified from sub_82986840 / sub_82999F78 / sub_8299B278 /
// sub_829931E8 in default_tu4.bin) without invoking guest code.

#pragma once

#include <cstdint>
#include <string>

namespace crimson::ui4 {

void SetGuestMemoryBase(const uint8_t* base);

// Polls active UI4 screen layers, logs transitions to diagnostics JSONL + log,
// and returns the active screen summary string (e.g. "L0:947_HUD").
std::string PollAndLog(uint64_t frame);

// Returns the latest observed active screen summary string.
std::string CurrentSummary();

}  // namespace crimson::ui4
