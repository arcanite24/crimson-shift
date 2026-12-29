// Wave 4 M7 unit tests + negative controls for FM4 TU4 Guest-Authoritative Native Audio.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <unordered_map>
#include <vector>

#include "native_audio/fm4_audio_policy.h"

namespace {

#define CHECK(expr)                                                                     \
  do {                                                                                  \
    if (!(expr)) {                                                                      \
      std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #expr);              \
      return 1;                                                                         \
    }                                                                                   \
  } while (0)

using namespace crimson::native_audio::fm4_audio;

int TestSelectiveCategoryIsolationAndProtection() {
  constexpr uint32_t kEng = 0x40100000u;
  std::unordered_map<uint32_t, float> mem;

  // Seed retail FM4 AudioEngineConfig.xml defaults across all 20 gains + MenuSoundFX (+1368).
  mem[kEng + kAudioEngineMenuSoundFxOfs] = 0.85f;  // PROTECTED
  for (size_t i = 0; i < kIsolatableDrivingGainOffsets.size(); ++i) {
    mem[kEng + kIsolatableDrivingGainOffsets[i]] = 0.5f + 0.02f * float(i);
  }
  mem[kEng + kAudioEngineGameMusicOfs] = 0.70f;
  for (uint32_t p : kProtectedUiGainOffsets) {
    if (p != kAudioEngineMenuSoundFxOfs) mem[kEng + p] = 0.72f;
  }

  auto rd = [&](uint32_t a, float& v) -> bool {
    auto it = mem.find(a);
    if (it == mem.end()) return false;
    v = it->second;
    return true;
  };
  auto wr = [&](uint32_t a, float v) { mem[a] = v; };

  SelectiveIsolationState st{};
  // 1. Activate driving isolation (native music off -> gameMusic stays intact).
  st.Sync(kEng, /*want_isolate_driving=*/true, /*want_isolate_music=*/false, rd, wr);
  CHECK(st.isolated);
  for (uint32_t ofs : kIsolatableDrivingGainOffsets) {
    CHECK(std::fabs(mem[kEng + ofs]) < 1e-6f);
  }
  // Verify FM4's new gameActiveAero (+1432) IS isolated!
  CHECK(std::fabs(mem[kEng + 1432u]) < 1e-6f);
  // Negative control: protected MenuSoundFX (+1368) and menuMusic/menuMovieMusic/menuUI/gameUI
  // (+1456..+1468) MUST NEVER be touched!
  CHECK(std::fabs(mem[kEng + kAudioEngineMenuSoundFxOfs] - 0.85f) < 1e-6f);
  for (uint32_t p : kProtectedUiGainOffsets) {
    CHECK(IsProtectedGainOffset(p));
    CHECK(mem[kEng + p] > 0.7f);
  }
  CHECK(std::fabs(mem[kEng + kAudioEngineGameMusicOfs] - 0.70f) < 1e-6f);

  // 2. Deactivate isolation -> every driving gain restores bit-identically!
  st.Sync(kEng, /*want_isolate_driving=*/false, /*want_isolate_music=*/false, rd, wr);
  CHECK(!st.isolated);
  for (size_t i = 0; i < kIsolatableDrivingGainOffsets.size(); ++i) {
    CHECK(std::fabs(mem[kEng + kIsolatableDrivingGainOffsets[i]] - (0.5f + 0.02f * float(i))) <
          1e-6f);
  }
  return 0;
}

int TestDroppableThrottleAndUndroppableNegativeControl() {
  // Droppable CCarAudioDeferred::Update (r8=0) throttles 3 of 4 ticks when driving audio active.
  CHECK(!ShouldThrottleDeferredAudioUpdate(kFnCarAudioDefUpdate, true, true, 0u, 4u));
  CHECK(ShouldThrottleDeferredAudioUpdate(kFnCarAudioDefUpdate, true, true, 1u, 4u));
  CHECK(ShouldThrottleDeferredAudioUpdate(kFnCarAudioDefUpdate, true, true, 2u, 4u));
  CHECK(ShouldThrottleDeferredAudioUpdate(kFnCarAudioDefUpdate, true, true, 3u, 4u));
  CHECK(!ShouldThrottleDeferredAudioUpdate(kFnCarAudioDefUpdate, true, true, 4u, 4u));
  // Never throttle when native driving audio is inactive.
  CHECK(!ShouldThrottleDeferredAudioUpdate(kFnCarAudioDefUpdate, true, false, 1u, 4u));

  // Negative control: Undroppable r8==1 functions MUST NEVER be throttled (even if caller bugs r8)!
  CHECK(!ShouldThrottleDeferredAudioUpdate(kFnAudioMgrDefUndroppable, false, true, 1u, 4u));
  CHECK(!ShouldThrottleDeferredAudioUpdate(kFnAudioMgrDefUndroppable, true, true, 1u, 4u));
  CHECK(!ShouldThrottleDeferredAudioUpdate(kFnCarAudioDefUndroppable, false, true, 1u, 4u));
  CHECK(!ShouldThrottleDeferredAudioUpdate(kFnCarAudioDefUndroppable, true, true, 1u, 4u));
  CHECK(!ShouldThrottleDeferredAudioUpdate(kFnCarAudioDefMute, true, true, 1u, 4u));
  return 0;
}

int TestThumbnailRejectionAndAdditive6ChMix() {
  // World-switch filter rejects UI thumbnail studios.
  CHECK(ShouldAllowAudioWorldSwitch("Alps"));
  CHECK(ShouldAllowAudioWorldSwitch("Homespace03"));
  CHECK(!ShouldAllowAudioWorldSwitch("UIThumbnail"));
  CHECK(!ShouldAllowAudioWorldSwitch("UIThumBig"));
  CHECK(!ShouldAllowAudioWorldSwitch(""));

  // Build synthetic 6-channel planar BE guest audio block with UI/VO signal in all 6 channels.
  constexpr uint32_t kFrames = 256u;
  std::vector<uint32_t> guest(6u * kFrames, 0u);
  for (uint32_t ch = 0u; ch < 6u; ++ch) {
    const float v = 0.1f * float(ch + 1u);
    for (uint32_t i = 0u; i < kFrames; ++i) guest[ch * kFrames + i] = WriteBeFloat(v);
  }
  std::vector<float> native_lr(kFrames * 2u, 0.0f);
  for (uint32_t i = 0u; i < kFrames; ++i) {
    native_lr[i * 2u + 0u] = 0.25f;
    native_lr[i * 2u + 1u] = -0.15f;
  }

  // Additive driving mix: FL/FR add native onto guest; C/LFE/SL/SR (ch2..5) remain 100% untouched!
  MixNativeStereoIntoGuestPlanar6ChBe(guest.data(), native_lr.data(), kFrames,
                                      /*replace_all_6ch=*/false, 1.0f);
  CHECK(std::fabs(ReadBeFloat(guest[0u * kFrames + 10u]) - 0.35f) < 1e-5f);
  CHECK(std::fabs(ReadBeFloat(guest[1u * kFrames + 10u]) - 0.05f) < 1e-5f);
  for (uint32_t ch = 2u; ch < 6u; ++ch) {
    CHECK(std::fabs(ReadBeFloat(guest[ch * kFrames + 10u]) - 0.1f * float(ch + 1u)) < 1e-5f);
  }

  // Native FMV replace mode: FL/FR replaced and ch2..5 zeroed cleanly.
  MixNativeStereoIntoGuestPlanar6ChBe(guest.data(), native_lr.data(), kFrames,
                                      /*replace_all_6ch=*/true, 1.0f);
  CHECK(std::fabs(ReadBeFloat(guest[0u * kFrames + 10u]) - 0.25f) < 1e-5f);
  CHECK(std::fabs(ReadBeFloat(guest[1u * kFrames + 10u]) - (-0.15f)) < 1e-5f);
  for (uint32_t ch = 2u; ch < 6u; ++ch) {
    CHECK(std::fabs(ReadBeFloat(guest[ch * kFrames + 10u])) < 1e-6f);
  }
  return 0;
}

int TestCollisionAndLandingTracker() {
  Fm4CollisionLandingTracker tr{};
  auto e0 = tr.Update(0u, 0.0f, 30.0f, 4u, 0.0f, 1.0f / 60.0f);
  CHECK(!e0.fire_collision && !e0.fire_landing);

  // Bowling pin knock -> triggers smashable break collision.
  auto e1 = tr.Update(5u, 0.0f, 28.0f, 4u, 0.0f, 1.0f / 60.0f);
  CHECK(e1.fire_collision && e1.collision_is_break && e1.collision_speed_mps >= 25.0f);

  // Airborne for 0.25s then touchdown -> triggers landing impact.
  for (int i = 0; i < 15; ++i) {
    auto ea = tr.Update(5u, 0.0f, 28.0f, 0u, 0.0f, 1.0f / 60.0f);
    CHECK(!ea.fire_landing);
  }
  auto el = tr.Update(5u, 0.0f, 28.0f, 4u, 0.8f, 1.0f / 60.0f);
  CHECK(el.fire_landing && el.landing_air_time_s >= 0.20f && el.landing_impact_mps >= 2.0f);
  return 0;
}

}  // namespace

int main() {
  if (TestSelectiveCategoryIsolationAndProtection() != 0) return 1;
  if (TestDroppableThrottleAndUndroppableNegativeControl() != 0) return 1;
  if (TestThumbnailRejectionAndAdditive6ChMix() != 0) return 1;
  if (TestCollisionAndLandingTracker() != 0) return 1;
  std::printf("fm4_audio_m7_tests: 4/4 PASS (selective isolation, undroppable guard, 6ch mix, "
              "collision/landing + negative controls)\n");
  return 0;
}
