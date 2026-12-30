// Native SSE4.1 / ARM64 NEON replacement of FM4 TU4's XDK LZX block decoders (Slice R5).
//
// 100% RE-verified FM4 TU4 (4D530910) addresses (config/mod/fm4-symbols.toml):
//   - sub_82C922F8 (size=1072 B, fnv1a=0xA5ADD167D9A254F9, caller sub_82C92728):
//       Aligned-offset LZX block decoder
//   - sub_82C91B90 (size=896 B,  fnv1a=0x0F7A76EEEE2216BB, caller sub_82C91F10):
//       Verbatim LZX block decoder (17-bit extra-bits double-refill path verified in
//       loc_82C91D24..loc_82C91DBC)
//   - 0x8220FCA0: 16-byte tail-copy select mask (16x 0x11)
//
// Decoder state (r3), identical 12 KB XDK LZX layout to FH1:
//   +0 window, +8 window mask, +12/+16/+20 repeated offsets R0-R2,
//   +24 main-tree table (1,024 16-bit entries for top 10 bits),
//   +2072 length-tree table (256 16-bit entries for top 8 bits),
//   +2584 main-tree code lengths, +3256 length-tree code lengths,
//   +3508 aligned-offset table (128 bytes), +3636 aligned-offset code lengths,
//   +3644 / +9020 main / length overflow trees,
//   +11012 input pointer, +11016 input end,
//   +11952 bit buffer, +11956 bits left (signed byte), +11960 window position on return,
//   +12004 extra bits per position slot, +12056 position slot bases.
// Arguments: r4 window position, r5 bytes to decode.
// Returns:   r3 = bytes decoded past request, or -1 (~0ull) when input ran out (state not saved).

#include "guest_native/lzx_decoder.h"

#include <algorithm>
#include <bit>
#include <cstdint>
#include <cstring>
#if defined(__SSE4_1__) || defined(_M_X64) || defined(_M_AMD64)
#include <smmintrin.h>
#define CRIMSON_LZX_SSE41 1
#elif defined(__aarch64__) || defined(_M_ARM64)
#include <arm_neon.h>
#define CRIMSON_LZX_NEON 1
#endif

#if !defined(CRIMSON_HOST_TEST_STANDALONE)
#include <rex/cvar.h>
#include <rex/perf/counter.h>
#include <rex/ppc/context.h>
#include <rex/system/xmemory.h>

#include "guest_native/guest_native.h"

REXCVAR_DEFINE_BOOL(crimson_guest_native_lzx, true, "Crimson Shift",
                    "Run native SSE4.1/NEON LZX block decoders for FM4 TU4 streaming workers "
                    "(sub_82C922F8 aligned + sub_82C91B90 verbatim)")
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
#endif

namespace crimson::guest_native {
namespace {

template <bool Flat>
struct Memory {
  uint8_t* base;

#if !defined(CRIMSON_HOST_TEST_STANDALONE)
  static bool SameView(uint32_t a, uint32_t b) {
    return rex::memory::detail::PhysicalHostOffset(a) ==
           rex::memory::detail::PhysicalHostOffset(b);
  }
#else
  static bool SameView(uint32_t, uint32_t) { return true; }
#endif

  uint8_t* host(uint32_t address) const {
    if constexpr (Flat) {
      return base + address;
    } else {
#if !defined(CRIMSON_HOST_TEST_STANDALONE)
      return base + address + rex::memory::detail::PhysicalHostOffset(address);
#else
      return base + address;
#endif
    }
  }

  uint32_t u8(uint32_t address) const { return *host(address); }

  int32_t s16(uint32_t address) const {
    uint16_t value;
    std::memcpy(&value, host(address), 2);
    return static_cast<int16_t>(std::byteswap(value));
  }

  uint32_t u32(uint32_t address) const {
    uint32_t value;
    std::memcpy(&value, host(address), 4);
    return std::byteswap(value);
  }

  void store8(uint32_t address, uint32_t value) const {
    *host(address) = static_cast<uint8_t>(value);
  }

  void store32(uint32_t address, uint32_t value) const {
    const uint32_t swapped = std::byteswap(value);
    std::memcpy(host(address), &swapped, 4);
  }

  void load16(uint32_t address, uint8_t* out) const {
    if (Flat || SameView(address, address + 15u)) {
      std::memcpy(out, host(address), 16);
    } else {
      for (uint32_t i = 0; i < 16u; ++i) out[i] = *host(address + i);
    }
  }

  void store16(uint32_t address, const uint8_t* in) const {
    if (Flat || SameView(address, address + 15u)) {
      std::memcpy(host(address), in, 16);
    } else {
      for (uint32_t i = 0; i < 16u; ++i) *host(address + i) = in[i];
    }
  }
};

inline uint32_t Slw(uint32_t value, uint32_t amount) {
  return (amount & 0x20u) ? 0u : (value << (amount & 0x1Fu));
}

inline uint32_t Srw(uint32_t value, uint32_t amount) {
  return (amount & 0x20u) ? 0u : (value >> (amount & 0x1Fu));
}

inline int32_t Extsb(int32_t value) { return static_cast<int8_t>(value); }

template <bool Flat>
struct Decoder {
  const Memory<Flat>& m;
  uint32_t state;
  uint32_t input;     // r30
  uint32_t bits;      // r10 (aligned) / r8 (verbatim)
  int32_t bits_left;  // r8  (aligned) / r31 (verbatim)

  void Refill16() {
    const uint32_t word = (m.u8(input + 1u) << 8) | m.u8(input);
    const uint32_t shift = static_cast<uint32_t>(-bits_left);
    input += 2u;
    bits_left = Extsb(bits_left + 16);
    bits |= Slw(word, shift);
  }

  // Single-refill consume for lengths <= 16 (main/length/aligned symbols, extra - 3 <= 14).
  void Consume(uint32_t length) {
    bits_left = Extsb(bits_left - static_cast<int32_t>(length));
    bits = Slw(bits, length);
    if (bits_left <= 0) Refill16();
  }

  // Double-refill consume for verbatim extra_bits (up to 17 bits: bits_left=1 - 17 = -16 ->
  // first refill leaves bits_left=0 <= 0 -> second refill required, matching sub_82C91B90).
  void ConsumeVerbatim(uint32_t length) {
    bits_left = Extsb(bits_left - static_cast<int32_t>(length));
    bits = Slw(bits, length);
    if (bits_left <= 0) {
      Refill16();
      if (bits_left <= 0) Refill16();
    }
  }

  int32_t Walk(int32_t entry, uint32_t bit, uint32_t tree) const {
    while (entry < 0) {
      const uint32_t set = (bit & bits) ? 1u : 0u;
      bit >>= 1;
      const uint32_t index = set - (static_cast<uint32_t>(entry) << 1);
      entry = m.s16(tree + ((index << 1) & ~1u));
    }
    return entry;
  }
};

template <bool Flat, bool Aligned>
uint64_t DecodeCore(uint32_t s, uint64_t position, uint64_t count, const Memory<Flat>& m,
                    const uint8_t* select) {
  const uint64_t end = position + count;
  const uint32_t input_end = m.u32(s + 11016u);
  const uint32_t window = m.u32(s + 0u);
  const uint32_t mask = m.u32(s + 8u);
  Decoder<Flat> d{m, s, m.u32(s + 11012u), m.u32(s + 11952u),
                  static_cast<int32_t>(m.u8(s + 11956u))};
  const uint32_t repeats = s + 12u;
  uint32_t r0 = m.u32(repeats);
  uint32_t r1 = m.u32(repeats + 4u);
  uint32_t r2 = m.u32(repeats + 8u);
  auto flush_repeats = [&]() {
    m.store32(repeats, r0);
    m.store32(repeats + 4u, r1);
    m.store32(repeats + 8u, r2);
  };

#if defined(CRIMSON_LZX_SSE41)
  const __m128i v_select = _mm_loadu_si128(reinterpret_cast<const __m128i*>(select));
  const __m128i v_iota = _mm_setr_epi8(0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15);
  const __m128i v_sign_flip = _mm_set1_epi8(static_cast<char>(0x80));
  const __m128i v_select_s = _mm_xor_si128(v_select, v_sign_flip);
#elif defined(CRIMSON_LZX_NEON)
  const uint8x16_t v_select = vld1q_u8(select);
  static constexpr uint8_t kIota[16] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};
  const uint8x16_t v_iota = vld1q_u8(kIota);
#endif

  while (static_cast<int32_t>(position) < static_cast<int32_t>(end)) {
    int32_t symbol = m.s16(s + 24u + ((d.bits >> 22) << 1));
    symbol = d.Walk(symbol, 0x00200000u, s + 3644u);
    if (d.input >= input_end) {
      flush_repeats();
      return ~0ull;
    }
    d.Consume(m.u8(s + 2584u + static_cast<uint32_t>(symbol)));
    const int32_t match = symbol - 256;
    if (match < 0) {
      m.store8(window + static_cast<uint32_t>(position), static_cast<uint32_t>(match));
      position += 1u;
      continue;
    }

    int32_t length_header = match & 7;
    if (length_header == 7) {
      int32_t length = m.s16(s + 2072u + ((d.bits >> 24) << 1));
      length = d.Walk(length, 0x00800000u, s + 9020u);
      d.Consume(m.u8(s + 3256u + static_cast<uint32_t>(length)));
      length_header = length + 7;
    }

    const int32_t slot = Extsb(match >> 3);
    uint32_t offset = 0u;
    if (slot <= 2) {
      if (slot == 0) {
        offset = r0;
      } else if (slot == 1) {
        offset = r1;
        r1 = r0;
        r0 = offset;
      } else {
        offset = r2;
        r2 = r0;
        r0 = offset;
      }
    } else if constexpr (Aligned) {
      // sub_82C922F8: Aligned-offset block extra-bits decode.
      const uint32_t slot_base_address = s + static_cast<uint32_t>(slot + 3014) * 4u;
      const uint32_t extra = m.u8(s + 12004u + static_cast<uint32_t>(slot));
      if (extra >= 3u) {
        uint32_t verbatim = 0u;
        if (extra != 3u) {
          verbatim = Srw(d.bits, 35u - extra);
          d.bits_left = Extsb(Extsb(d.bits_left) - static_cast<int32_t>(extra) + 3);
          d.bits = Slw(d.bits, extra - 3u);
          if (d.bits_left <= 0) d.Refill16();
        }
        const int32_t aligned = static_cast<int8_t>(m.u8(s + 3508u + (d.bits >> 25)));
        const uint32_t slot_base = m.u32(slot_base_address);
        d.Consume(m.u8(s + 3636u + static_cast<uint32_t>(aligned)));
        offset = slot_base + (verbatim << 3) + static_cast<uint32_t>(aligned);
      } else if (extra != 0u) {
        const uint32_t verbatim = Srw(d.bits, 32u - extra);
        d.Consume(extra);
        offset = m.u32(slot_base_address) + verbatim;
      } else {
        offset = m.u32(slot_base_address);
      }
      r2 = r1;
      r1 = r0;
      r0 = offset;
    } else {
      // sub_82C91B90: Verbatim block extra-bits decode (slot==3 uses slot_bases[3],
      // slot>3 reads `extra` verbatim bits with up to two 16-bit refills).
      if (slot <= 3) {
        offset = m.u32(s + 12068u);
      } else {
        const uint32_t slot_base_address = s + static_cast<uint32_t>(slot + 3014) * 4u;
        const uint32_t extra = m.u8(s + 12004u + static_cast<uint32_t>(slot));
        const uint32_t verbatim = Srw(d.bits, 32u - extra);
        d.ConsumeVerbatim(extra);
        offset = m.u32(slot_base_address) + verbatim;
      }
      r2 = r1;
      r1 = r0;
      r0 = offset;
    }

    uint32_t length = static_cast<uint32_t>(length_header + 2);
    uint32_t source = (static_cast<uint32_t>(position) - offset) & mask;
    const uint32_t distance = static_cast<uint32_t>(position) - source;
    if (distance < length && distance < 16u) {
      for (; length; --length) {
        m.store8(window + static_cast<uint32_t>(position), m.u8(window + source));
        ++source;
        ++position;
      }
      continue;
    }

    uint8_t chunk[16];
    if (static_cast<int32_t>(length) > 16) {
      const uint32_t chunks = ((length - 17u) >> 4) + 1u;
      if constexpr (Flat) {
        uint8_t* dst = m.host(window + static_cast<uint32_t>(position));
        const uint8_t* src = m.host(window + source);
        for (uint32_t i = 0; i < chunks; ++i) {
          std::memcpy(dst + i * 16u, src + i * 16u, 16);
        }
        source += chunks * 16u;
        position += chunks * 16u;
      } else {
        for (uint32_t i = 0; i < chunks; ++i) {
          m.load16(window + source, chunk);
          m.store16(window + static_cast<uint32_t>(position), chunk);
          source += 16u;
          position += 16u;
        }
      }
      length -= chunks * 16u;
    }

    // Final 1..16 bytes: masked 16-byte store matching VMX128 lvsr/vcmpgtub/vsel.
    const uint32_t shift = (length - 1u) & 15u;
    uint8_t destination[16];
    m.load16(window + source, chunk);
    m.load16(window + static_cast<uint32_t>(position), destination);
#if defined(CRIMSON_LZX_SSE41)
    const __m128i v_perm = _mm_add_epi8(_mm_set1_epi8(static_cast<char>(16u - shift)), v_iota);
    const __m128i v_mask = _mm_cmpgt_epi8(v_select_s, _mm_xor_si128(v_perm, v_sign_flip));
    const __m128i v_src = _mm_loadu_si128(reinterpret_cast<const __m128i*>(chunk));
    const __m128i v_dst = _mm_loadu_si128(reinterpret_cast<const __m128i*>(destination));
    _mm_storeu_si128(reinterpret_cast<__m128i*>(destination),
                     _mm_blendv_epi8(v_dst, v_src, v_mask));
#elif defined(CRIMSON_LZX_NEON)
    const uint8x16_t v_perm = vaddq_u8(vdupq_n_u8(static_cast<uint8_t>(16u - shift)), v_iota);
    const uint8x16_t v_mask = vcgtq_u8(v_select, v_perm);
    const uint8x16_t v_res = vbslq_u8(v_mask, vld1q_u8(chunk), vld1q_u8(destination));
    vst1q_u8(destination, v_res);
#else
    for (uint32_t i = 0; i < 16u; ++i) {
      const uint8_t permute = static_cast<uint8_t>(16u - shift + i);
      if (select[i] > permute) destination[i] = chunk[i];
    }
#endif
    m.store16(window + static_cast<uint32_t>(position), destination);
    position += length;
  }

  flush_repeats();
  m.store8(s + 11956u, static_cast<uint32_t>(d.bits_left));
  m.store32(s + 11952u, d.bits);
  m.store32(s + 11012u, d.input);
  m.store32(s + 11960u, mask & static_cast<uint32_t>(position));
  return position - end;
}

#if !defined(CRIMSON_HOST_TEST_STANDALONE)
constexpr uint32_t kStateSize = 12056u + 64u * 4u;

template <bool Aligned>
bool NativeDecode(PPCContext& ctx, uint8_t* base) {
  rex::perf::ScopedCounterNs census(rex::perf::CounterId::kTitleLzxNs,
                                    rex::perf::CounterId::kTitleLzxCalls);
  const Memory<false> m{base};
  uint8_t select[16];
  m.load16(kFm4LzxCopyMaskAddr, select);
  const uint32_t s = ctx.r3.u32;
  const uint32_t window = m.u32(s);
  const uint32_t window_end =
      window + std::max(m.u32(s + 8u) + 1u + 16u, ctx.r4.u32 + ctx.r5.u32 + 257u + 16u);
  const uint32_t input = m.u32(s + 11012u);
  const uint32_t input_end = m.u32(s + 11016u) + 4u;
  const uint32_t offset = rex::memory::detail::PhysicalHostOffset(s);
  using M = Memory<false>;
  if (M::SameView(s, s + kStateSize) && M::SameView(s, window) && M::SameView(s, window_end) &&
      M::SameView(s, input) && M::SameView(s, input_end) && window_end > window &&
      input_end > input) {
    ctx.r3.u64 = DecodeCore<true, Aligned>(s, ctx.r4.u64, ctx.r5.u64,
                                           Memory<true>{base + offset}, select);
  } else {
    ctx.r3.u64 = DecodeCore<false, Aligned>(s, ctx.r4.u64, ctx.r5.u64, m, select);
  }
  return true;
}

size_t DecoderWrites(const PPCContext& ctx, uint8_t* base, GuestRange* ranges) {
  const Memory<false> m{base};
  const uint32_t s = ctx.r3.u32;
  ranges[0] = {m.u32(s) + ctx.r4.u32, ctx.r5.u32 + 257u + 16u};
  ranges[1] = {s + 12u, 12u};
  ranges[2] = {s + 11012u, 11964u - 11012u};
  return 3u;
}

bool DecoderEnabled() { return REXCVAR_GET(crimson_guest_native_lzx); }

Replacement lzx_aligned_replacement = {
    .name = "lzx.decode_aligned",
    .guest_address = kFm4LzxAlignedAddr,
    .guest_code_size = kFm4LzxAlignedSize,
    .guest_code_fnv1a = kFm4LzxAlignedFnv1a,
    .returns = kReturnR3,
    .enabled = DecoderEnabled,
    .native = NativeDecode<true>,
    .written = DecoderWrites,
};

Replacement lzx_verbatim_replacement = {
    .name = "lzx.decode_verbatim",
    .guest_address = kFm4LzxVerbatimAddr,
    .guest_code_size = kFm4LzxVerbatimSize,
    .guest_code_fnv1a = kFm4LzxVerbatimFnv1a,
    .returns = kReturnR3,
    .enabled = DecoderEnabled,
    .native = NativeDecode<false>,
    .written = DecoderWrites,
};
#endif

}  // namespace

uint64_t DecodeLzxAlignedBlockFlatForTest(uint8_t* base, uint32_t state_addr, uint32_t position,
                                          uint32_t count, const uint8_t select_mask[16]) {
  return DecodeCore<true, true>(state_addr, position, count, Memory<true>{base}, select_mask);
}

uint64_t DecodeLzxVerbatimBlockFlatForTest(uint8_t* base, uint32_t state_addr, uint32_t position,
                                           uint32_t count, const uint8_t select_mask[16]) {
  return DecodeCore<true, false>(state_addr, position, count, Memory<true>{base}, select_mask);
}

}  // namespace crimson::guest_native

#if !defined(CRIMSON_HOST_TEST_STANDALONE)
CRIMSON_GUEST_NATIVE(82C922F8, ::crimson::guest_native::lzx_aligned_replacement)
CRIMSON_GUEST_NATIVE(82C91B90, ::crimson::guest_native::lzx_verbatim_replacement)
#endif
