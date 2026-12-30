#pragma once

#include <cstdint>

namespace crimson::guest_native {

// Verified FM4 TU4 (4D530910) XDK LZX block decoder addresses & invariants:
//   - sub_82C922F8: Aligned-offset LZX block decoder (1072 B, fnv1a=0xA5ADD167D9A254F9)
//   - sub_82C91B90: Verbatim LZX block decoder       ( 896 B, fnv1a=0x0F7A76EEEE2216BB)
//   - 0x8220FCA0:   16-byte SIMD tail-copy select mask (16x 0x11)
constexpr uint32_t kFm4LzxAlignedAddr = 0x82C922F8u;
constexpr uint32_t kFm4LzxAlignedSize = 1072u;
constexpr uint64_t kFm4LzxAlignedFnv1a = 0xA5ADD167D9A254F9ull;

constexpr uint32_t kFm4LzxVerbatimAddr = 0x82C91B90u;
constexpr uint32_t kFm4LzxVerbatimSize = 896u;
constexpr uint64_t kFm4LzxVerbatimFnv1a = 0x0F7A76EEEE2216BBull;

constexpr uint32_t kFm4LzxCopyMaskAddr = 0x8220FCA0u;

// Standalone host-memory entry points for Release-safe unit tests & negative controls.
// `base` is a flat guest-addressable buffer where all pointers inside `state_addr` are offsets
// from `base` (big-endian guest layout identical to Xbox 360 TU4). Returns bytes decoded past
// `count`, or ~0ull (-1) on input exhaustion.
uint64_t DecodeLzxAlignedBlockFlatForTest(uint8_t* base, uint32_t state_addr, uint32_t position,
                                          uint32_t count, const uint8_t select_mask[16]);
uint64_t DecodeLzxVerbatimBlockFlatForTest(uint8_t* base, uint32_t state_addr, uint32_t position,
                                           uint32_t count, const uint8_t select_mask[16]);

}  // namespace crimson::guest_native
