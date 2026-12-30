// Release-safe (-DNDEBUG) unit tests & negative controls for FM4 TU4's native SSE4.1/NEON
// LZX block decoders (sub_82C922F8 aligned + sub_82C91B90 verbatim).

#include <bit>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

#include "guest_native/lzx_decoder.h"

namespace {

int g_failures = 0;

#define CHECK(cond)                                                                              \
  do {                                                                                           \
    if (!(cond)) {                                                                               \
      std::fprintf(stderr, "FAIL [%s:%d]: %s\n", __FILE__, __LINE__, #cond);                     \
      ++g_failures;                                                                              \
    }                                                                                            \
  } while (false)

constexpr uint8_t kCopyMask[16] = {
    0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x11,
    0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x11,
};

void WriteBe16(uint8_t* mem, uint32_t addr, uint16_t val) {
  const uint16_t be = std::byteswap(val);
  std::memcpy(mem + addr, &be, 2);
}

void WriteBe32(uint8_t* mem, uint32_t addr, uint32_t val) {
  const uint32_t be = std::byteswap(val);
  std::memcpy(mem + addr, &be, 4);
}

uint32_t ReadBe32(const uint8_t* mem, uint32_t addr) {
  uint32_t be = 0;
  std::memcpy(&be, mem + addr, 4);
  return std::byteswap(be);
}

// Helper to pack MSB-first bits into LZX's 16-bit little-endian stream words.
struct BitWriter {
  std::vector<uint8_t> bytes;
  uint32_t cur = 0;
  int count = 0;

  void Put(uint32_t value, int bits) {
    for (int i = bits - 1; i >= 0; --i) {
      cur = (cur << 1) | ((value >> i) & 1u);
      ++count;
      if (count == 16) {
        bytes.push_back(static_cast<uint8_t>(cur & 0xFFu));
        bytes.push_back(static_cast<uint8_t>((cur >> 8) & 0xFFu));
        cur = 0;
        count = 0;
      }
    }
  }

  void Flush() {
    if (count > 0) {
      cur <<= (16 - count);
      bytes.push_back(static_cast<uint8_t>(cur & 0xFFu));
      bytes.push_back(static_cast<uint8_t>((cur >> 8) & 0xFFu));
      cur = 0;
      count = 0;
    }
    // Trailing guard words so refill never reads past buffer.
    for (int i = 0; i < 4; ++i) bytes.push_back(0);
  }
};

// Build a synthetic guest memory arena with:
//   - state @ 0x1000 (size ~12312 B)
//   - input @ 0x5000
//   - window @ 0x8000 (size 0x80000 = 512 KiB, mask = 0x7FFFF)
// Using fixed-width 10-bit main symbols (direct 10-bit lookup table at +24) and 3-bit aligned
// symbols (direct 7-bit lookup table at +3508) and 8-bit length symbols (table at +2072).
struct LzxTestFixture {
  std::vector<uint8_t> mem;
  static constexpr uint32_t kState = 0x1000u;
  static constexpr uint32_t kInput = 0x5000u;
  static constexpr uint32_t kWindow = 0x8000u;
  static constexpr uint32_t kWindowMask = 0x7FFFFu;

  LzxTestFixture() : mem(0x90000u, 0u) {
    WriteBe32(mem.data(), kState + 0u, kWindow);
    WriteBe32(mem.data(), kState + 8u, kWindowMask);
    WriteBe32(mem.data(), kState + 12u, 1u);  // R0
    WriteBe32(mem.data(), kState + 16u, 1u);  // R1
    WriteBe32(mem.data(), kState + 20u, 1u);  // R2

    // Map every 10-bit code c (0..1023) to symbol c (len=10) for symbols 0..655.
    for (uint32_t c = 0; c < 1024u; ++c) {
      WriteBe16(mem.data(), kState + 24u + c * 2u, static_cast<uint16_t>(c));
    }
    for (uint32_t sym = 0; sym < 656u; ++sym) {
      mem[kState + 2584u + sym] = 10u;
    }

    // Length tree: 8-bit direct codes 0..248 -> length symbol c (len=8).
    for (uint32_t c = 0; c < 256u; ++c) {
      WriteBe16(mem.data(), kState + 2072u + c * 2u, static_cast<uint16_t>(c));
      if (c < 249u) mem[kState + 3256u + c] = 8u;
    }

    // Aligned-offset tree: top 3 bits of 7-bit index -> symbol 0..7 (len=3).
    for (uint32_t idx = 0; idx < 128u; ++idx) {
      mem[kState + 3508u + idx] = static_cast<uint8_t>(idx >> 4);
    }
    for (uint32_t sym = 0; sym < 8u; ++sym) {
      mem[kState + 3636u + sym] = 3u;
    }

    // Standard LZX extra_bits (+12004) and slot_bases (+12056) for slots 0..41.
    // Slot 0..2 are R0..R2; slot 3 has base=1, extra=0; slot 4 has base=2, extra=1;
    // slot 8 has base=16, extra=3; slot 10 has base=32, extra=4;
    // slot 36 has base=131072, extra=17 (tests verbatim 17-bit double-refill!).
    static constexpr uint8_t kExtra[42] = {
        0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9,
        9, 10, 10, 11, 11, 12, 12, 13, 13, 14, 14, 15, 15, 16, 16, 17, 17, 17, 17, 17, 17,
    };
    uint32_t base = 0;
    for (uint32_t slot = 0; slot < 42u; ++slot) {
      mem[kState + 12004u + slot] = kExtra[slot];
      // LZX stores adjusted offset = base - 2 for slots >= 3 (slot 3 -> offset 1).
      const uint32_t offset_base = (slot >= 3u) ? (base - 2u) : 0u;
      WriteBe32(mem.data(), kState + 12056u + slot * 4u, offset_base);
      base += (1u << kExtra[slot]);
    }
  }

  void LoadBits(const BitWriter& bw, uint32_t valid_byte_limit) {
    std::memcpy(mem.data() + kInput, bw.bytes.data(), bw.bytes.size());
    // Prime the 32-bit bit buffer with first two 16-bit LE words (bits_left = 16, input = kInput+4)
    // matching XDK LZX invariant where bit_buf holds bits_left + 16 bits.
    const uint32_t w0 = static_cast<uint32_t>(bw.bytes[0]) | (static_cast<uint32_t>(bw.bytes[1]) << 8);
    const uint32_t w1 = static_cast<uint32_t>(bw.bytes[2]) | (static_cast<uint32_t>(bw.bytes[3]) << 8);
    WriteBe32(mem.data(), kState + 11952u, (w0 << 16) | w1);
    mem[kState + 11956u] = 16u;
    WriteBe32(mem.data(), kState + 11012u, kInput + 4u);
    WriteBe32(mem.data(), kState + 11016u, kInput + valid_byte_limit);
  }
};

void TestAlignedLzxBlockAndMaskedSimdCopy() {
  LzxTestFixture f;
  // Seed sentinel bytes beyond decoded range to verify masked 16-byte tail store preserves them.
  std::memset(f.mem.data() + LzxTestFixture::kWindow, 0xCC, 256);

  // Pre-seed window[0..39] with a known 40-byte pattern so matches can copy >16B + masked tail.
  for (uint32_t i = 0; i < 40u; ++i) {
    f.mem[LzxTestFixture::kWindow + i] = static_cast<uint8_t>(0x30u + i);
  }

  BitWriter bw;
  // 1. Literal 'Z' (0x5A) at pos 40 -> pos 41.
  bw.Put(0x5Au, 10);
  // 2. Match via slot 10 (base=30, extra=4): verbatim=(1 bit: 0), aligned=(3 bits: 5) -> offset=35.
  //    length_header=7 + len_tree=15 -> length = 7 + 15 + 2 = 24 bytes (>16B chunk + 8B masked tail!).
  //    At pos 41, source = 41 - 35 = 6 -> copies window[6..29] to window[41..64] -> pos 65.
  bw.Put(256u + (10u << 3) + 7u, 10);
  bw.Put(15u, 8);   // extra length 15 -> total length 24
  bw.Put(0u, 1);    // extra - 3 = 1 verbatim bit
  bw.Put(5u, 3);    // aligned symbol 5 -> offset = 30 + (0<<3) + 5 = 35
  // 3. Overlapping short copy (distance=1 < 16) via slot 3 (offset=1, extra=0), length_header=4 (len=6):
  //    repeats last byte window[64] (= 0x30+29 = 0x4D) 6 times into window[65..70] -> pos 71.
  bw.Put(256u + (3u << 3) + 4u, 10);
  // 4. Repeat offset R1 (which now holds 35!) via slot 1, length_header=3 (len=5):
  //    at pos 71, source = 71 - 35 = 36 -> copies window[36..40] (4 pattern bytes + 'Z') -> pos 76.
  bw.Put(256u + (1u << 3) + 3u, 10);
  bw.Flush();

  f.LoadBits(bw, static_cast<uint32_t>(bw.bytes.size()));
  const uint64_t overshoot = crimson::guest_native::DecodeLzxAlignedBlockFlatForTest(
      f.mem.data(), LzxTestFixture::kState, 40u, 36u, kCopyMask);
  CHECK(overshoot == 0ull);
  CHECK(ReadBe32(f.mem.data(), LzxTestFixture::kState + 11960u) == 76u);

  const uint8_t* w = f.mem.data() + LzxTestFixture::kWindow;
  CHECK(w[40] == 0x5Au);
  for (uint32_t i = 0; i < 24u; ++i) CHECK(w[41 + i] == static_cast<uint8_t>(0x36u + i));
  for (uint32_t i = 0; i < 6u; ++i) CHECK(w[65 + i] == 0x4Du);
  CHECK(w[71] == 0x30u + 36u);
  CHECK(w[72] == 0x30u + 37u);
  CHECK(w[73] == 0x30u + 38u);
  CHECK(w[74] == 0x30u + 39u);
  CHECK(w[75] == 0x5Au);
  // Sentinel past pos 76 MUST be untouched by the 16-byte masked SIMD tail store!
  for (uint32_t i = 76; i < 96u; ++i) CHECK(w[i] == 0xCCu);
}

void TestVerbatimLzx17BitDoubleRefillAndNegativeControl() {
  LzxTestFixture f;
  // Place a recognizable 20-byte pattern far back in the 512 KiB window so a 17-bit extra-bits
  // verbatim offset (slot 36: extra = 17) hits it cleanly!
  constexpr uint32_t kStartPos = 300000u;
  constexpr uint32_t kVerbatimExtraVal = 12345u;
  const uint32_t kSlot36Base = ReadBe32(f.mem.data(), LzxTestFixture::kState + 12056u + 36u * 4u);
  const uint32_t kTargetOffset = kSlot36Base + kVerbatimExtraVal;
  const uint32_t kSrcPos = kStartPos - kTargetOffset;
  for (uint32_t i = 0; i < 20u; ++i) {
    f.mem[LzxTestFixture::kWindow + kSrcPos + i] = static_cast<uint8_t>(0xA0u + i);
  }
  std::memset(f.mem.data() + LzxTestFixture::kWindow + kStartPos, 0xEE, 64);

  BitWriter bw;
  // Consume 15 bits via 1 literal + 5 dummy bits? Easier: start with bits_left = 11, then
  // emit 10-bit match symbol -> bits_left becomes 1! Then slot 36 consumes 17 bits ->
  // 1 - 17 = -16 -> first refill -> 0 (<= 0!) -> SECOND refill -> 16!
  // Let's emit:
  //   1) Match slot 36, length_header=7, len_tree=11 -> length = 7 + 11 + 2 = 20 bytes
  //   2) Literal '!' (0x21) immediately after to prove bitstream stayed 100% aligned after double-refill!
  bw.Put(256u + (36u << 3) + 7u, 10);
  bw.Put(11u, 8);
  bw.Put(kVerbatimExtraVal, 17);
  bw.Put(0x21u, 10);
  bw.Flush();

  f.LoadBits(bw, static_cast<uint32_t>(bw.bytes.size()));
  // Adjust initial bits_left to 11 so after 10-bit symbol + 8-bit length -> wait:
  // 16 - 10 = 6; 6 - 8 = -2 -> refill -> 14. To force bits_left == 1 right before the 17-bit read,
  // use length_header=5 (no length tree, total len = 7 bytes) with initial bits_left = 11:
  // 11 - 10 = 1 -> then ConsumeVerbatim(17): 1 - 17 = -16 -> Refill16 (0) -> Refill16 (16)!
  BitWriter bw17;
  bw17.Put(256u + (36u << 3) + 5u, 10);  // slot 36, len=7
  bw17.Put(kVerbatimExtraVal, 17);       // 17-bit verbatim offset -> triggers DOUBLE refill!
  bw17.Put(0x21u, 10);                   // literal '!' proving exact bit alignment afterward
  bw17.Flush();

  f.LoadBits(bw17, static_cast<uint32_t>(bw17.bytes.size()));
  // Set bits_left = 11 (meaning 11 bits valid in top of word0 before refill triggers at <=0).
  // Wait: the hardware bit buffer already has 32 bits loaded (w0<<16 | w1); setting bits_left=11
  // means after consuming 10 bits, bits_left=1, and the next 17 bits are at bit 31..15 of d.bits!
  // Let's keep bits_left=16 cleanly and instead emit 3 literals (3*10=30 bits: 16->6->-4(+16=12)->2)
  // wait: 16 -> -10=6 -> -10=-4(+16=12) -> -10=2; still not 1. With 9-bit code length on literal 0x41:
  // 16 - 9 = 7 -> -10 = -3 (+16=13) -> -10 = 3 -> ... Or 15-bit dummy? Even simpler:
  // Set code length of literal 0x41 to 5 bits (put 0x41<<5 in 5 bits), then:
  // 16 - 5 = 11; 11 - 10 = 1 -> EXACTLY bits_left == 1 right before the 17-bit read!
  f.mem[LzxTestFixture::kState + 2584u + 0x41u] = 5u;
  for (uint32_t lo = 0; lo < 32u; ++lo) {
    WriteBe16(f.mem.data(), LzxTestFixture::kState + 24u + ((0x1Fu << 5) | lo) * 2u, 0x41u);
  }
  BitWriter bw_exact;
  bw_exact.Put(0x1Fu, 5);                     // 5-bit literal 'A' -> bits_left: 16 -> 11
  bw_exact.Put(256u + (36u << 3) + 5u, 10);   // 10-bit match slot 36, len=7 -> bits_left: 11 -> 1!
  bw_exact.Put(kVerbatimExtraVal, 17);        // 17-bit extra -> 1 - 17 = -16 -> DOUBLE REFILL -> 16!
  bw_exact.Put(0x21u, 10);                    // 10-bit literal '!' -> verifies exact bitstream phase!
  bw_exact.Flush();

  f.LoadBits(bw_exact, static_cast<uint32_t>(bw_exact.bytes.size()));
  const uint64_t over = crimson::guest_native::DecodeLzxVerbatimBlockFlatForTest(
      f.mem.data(), LzxTestFixture::kState, kStartPos, 9u, kCopyMask);
  CHECK(over == 0ull);
  CHECK(ReadBe32(f.mem.data(), LzxTestFixture::kState + 11960u) == kStartPos + 9u);

  const uint8_t* dst = f.mem.data() + LzxTestFixture::kWindow + kStartPos;
  CHECK(dst[0] == 0x41u);  // 'A'
  for (uint32_t i = 0; i < 7u; ++i) {
    // At pos kStartPos+1, source = (kStartPos+1) - kTargetOffset = kSrcPos + 1
    CHECK(dst[1 + i] == static_cast<uint8_t>(0xA0u + 1u + i));
  }
  CHECK(dst[8] == 0x21u);  // '!' proves exact bit alignment after 17-bit double-refill!
  CHECK(dst[9] == 0xEEu);  // sentinel preserved

  // NEGATIVE CONTROL 1: Truncated input (input >= input_end) MUST return ~0ull (-1)
  // and MUST NOT overwrite saved window_pos (+11960).
  WriteBe32(f.mem.data(), LzxTestFixture::kState + 11960u, 0x12345678u);
  f.LoadBits(bw_exact, 4u);  // input == input_end == kInput + 4
  const uint64_t trunc_ret = crimson::guest_native::DecodeLzxVerbatimBlockFlatForTest(
      f.mem.data(), LzxTestFixture::kState, kStartPos, 9u, kCopyMask);
  CHECK(trunc_ret == ~0ull);
  CHECK(ReadBe32(f.mem.data(), LzxTestFixture::kState + 11960u) == 0x12345678u);

  // NEGATIVE CONTROL 2: Corrupting 1 bit of the 17-bit verbatim offset MUST change decoded bytes.
  BitWriter bw_corrupt;
  bw_corrupt.Put(0x1Fu, 5);
  bw_corrupt.Put(256u + (36u << 3) + 5u, 10);
  bw_corrupt.Put(kVerbatimExtraVal ^ 1u, 17);  // off-by-1 offset
  bw_corrupt.Put(0x21u, 10);
  bw_corrupt.Flush();
  f.LoadBits(bw_corrupt, static_cast<uint32_t>(bw_corrupt.bytes.size()));
  const uint64_t corr_over = crimson::guest_native::DecodeLzxVerbatimBlockFlatForTest(
      f.mem.data(), LzxTestFixture::kState, kStartPos, 9u, kCopyMask);
  CHECK(corr_over == 0ull);
  CHECK(dst[1] != static_cast<uint8_t>(0xA0u + 1u));
}

}  // namespace

int main() {
  TestAlignedLzxBlockAndMaskedSimdCopy();
  TestVerbatimLzx17BitDoubleRefillAndNegativeControl();
  if (g_failures > 0) {
    std::fprintf(stderr, "lzx_decoder_tests: %d failure(s)\n", g_failures);
    return 1;
  }
  std::printf("lzx_decoder_tests: ALL PASS\n");
  return 0;
}
