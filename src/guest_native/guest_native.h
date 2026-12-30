#pragma once

// Hand-written native replacements of hot recompiled guest functions, ported
// from Pinyon Shift & Lavender Shift (src/guest_native).

#include <atomic>
#include <cstddef>
#include <cstdint>

#include <rex/ppc/context.h>
#include <rex/ppc/func.h>

namespace crimson::guest_native {

enum ReturnRegisters : uint32_t {
  kReturnNone = 0,
  kReturnR3 = 1u << 0,
  kReturnF1 = 1u << 1,
  kReturnV3 = 1u << 2,
};

struct GuestRange {
  uint32_t address;
  uint32_t size;
};

constexpr size_t kMaxWrittenRanges = 4;

struct Stats {
  std::atomic<uint64_t> native{0};
  std::atomic<uint64_t> declined{0};
  std::atomic<uint64_t> original{0};
  std::atomic<uint64_t> verified{0};
  std::atomic<uint64_t> mismatched{0};
  std::atomic<uint64_t> native_ns{0};
  std::atomic<uint64_t> original_ns{0};
};

struct Replacement {
  const char* name;
  uint32_t guest_address;
  uint32_t guest_code_size;
  uint64_t guest_code_fnv1a;
  uint32_t returns;
  bool (*enabled)();
  bool (*native)(PPCContext& ctx, uint8_t* base);
  size_t (*written)(const PPCContext& ctx, uint8_t* base, GuestRange* ranges);
  void (*verify)(Replacement& self, PPCFunc* original, PPCContext& ctx, uint8_t* base) = nullptr;
  Stats stats;
  std::atomic<int> code_state{0};
};

void Dispatch(Replacement& replacement, PPCFunc* original, PPCContext& ctx, uint8_t* base);

struct Declared {
  explicit Declared(Replacement& replacement);
};
size_t CheckAllGuestCode(uint8_t* base);
void RecordSummary();
uint64_t HashGuestCode(const uint8_t* code, uint32_t size);

using NativeAudioPullFn = int (*)(void* user, float* out_interleaved_lr, int frames);
void InstallAudioFrameSource();
void SetNativeFmvAudioSource(NativeAudioPullFn fn, void* user);
bool IsNativeFmvAudioActive();
void SetNativeAudioEngineSource(NativeAudioPullFn fn, void* user);
bool IsNativeAudioEngineActive();
void SetNativeDrivingAudioActive(bool active);
bool IsNativeDrivingAudioActive();
float GetGuestVoDuckScalar();
bool IsGuestAudioPaused();
bool IsAutoVistaAudioActive();
bool IsDlcVoBankLoaded();
int32_t GetGuestRadioStation(int32_t* out_off_index = nullptr);
void SetGuestVoPassthroughActive(bool active);
bool IsGuestVoPassthroughActive();
bool IsGuestVoSpeechEnergyActive();
void FlushAudioDumpWav();
void SetSessionXenosAudioTapEnabled(bool enabled);
uint32_t CopyRecentXenosPcm(float* out_interleaved_lr, uint32_t max_frames,
                            uint32_t* out_sample_rate);
bool IsSceneCullEnabled();

}  // namespace crimson::guest_native

#define CRIMSON_GUEST_NATIVE_JOIN2(a, b) a##b
#define CRIMSON_GUEST_NATIVE_JOIN(a, b) CRIMSON_GUEST_NATIVE_JOIN2(a, b)

#define CRIMSON_GUEST_NATIVE(hex, replacement)                                 \
  static ::crimson::guest_native::Declared CRIMSON_GUEST_NATIVE_JOIN(           \
      crimson_guest_native_declared_, hex){replacement};                       \
  extern "C" REX_FUNC(CRIMSON_GUEST_NATIVE_JOIN(__imp__sub_, hex));            \
  extern "C" REX_FUNC(CRIMSON_GUEST_NATIVE_JOIN(sub_, hex)) {                  \
    ::crimson::guest_native::Dispatch(                                         \
        replacement, &CRIMSON_GUEST_NATIVE_JOIN(__imp__sub_, hex), ctx, base); \
  }
