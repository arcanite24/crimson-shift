// Crimson Shift - Verified FM4 TU4 selective CAudioEngine isolation & droppable-only
// CCarAudioDeferred throttling (Wave 4 M7).
//
// All addresses verified in .local/re/wave3_wave4_re.md Section 5:
//   0x822B87A0: CAudioEngine::Update — selective isolation of +1396..+1448 (incl.
//               gameActiveAero +1432), strictly PROTECTING MenuSoundFX (+1368) and
//               menuMusic/menuMovieMusic/menuUI/gameUI (+1456..+1468), plus reading
//               live VO duck scalar (+1592) and is_game_paused (+913).
//   0x82351BB0: CCarAudioDeferred::Update (droppable r8=0) — selectively throttled
//               ONLY while native driving audio is active.
//   NEVER touches undroppable CAudioManagerDeferred::UndroppableUpdate (0x823A6610, r8=1)
//   or CCarAudioDeferred::UndroppableUpdate (0x82A819D0, r8=1) -> 0 XMA stalls!
//   0x823CAE18: CAudioManager::LoadAutoVistaProject (read-only observer).
//   0x823C3308: LoadVoBankDlc VO_DLC.fev (read-only observer).

#include "guest_native/guest_native.h"

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <mutex>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>

#include "diagnostics/cpu_profiler.h"
#include "native_audio/fm4_audio_policy.h"

REXCVAR_DEFINE_BOOL(crimson_guest_native_audio_update, true, "Crimson Shift",
                    "Enable verified selective CAudioEngine/CCarAudioDeferred isolation for FM4 TU4")
    .lifecycle(rex::cvar::Lifecycle::kHotReload);

namespace crimson::guest_native {
namespace {

std::mutex g_isolation_mutex;
native_audio::fm4_audio::SelectiveIsolationState g_isolation_state;
std::atomic<float> g_guest_vo_duck_scalar{1.0f};
std::atomic<bool> g_guest_audio_paused{false};
std::atomic<bool> g_autovista_audio_active{false};
std::atomic<bool> g_dlc_vo_bank_loaded{false};
std::atomic<uint64_t> g_car_def_update_calls{0};
std::atomic<uint64_t> g_car_def_throttled{0};

inline float ReadGuestF32Direct(const uint8_t* base, uint32_t addr) {
  uint32_t raw = 0u;
  std::memcpy(&raw, base + addr, sizeof(raw));
  return native_audio::fm4_audio::ReadBeFloat(raw);
}

inline void WriteGuestF32Direct(uint8_t* base, uint32_t addr, float val) {
  const uint32_t be = native_audio::fm4_audio::WriteBeFloat(val);
  std::memcpy(base + addr, &be, sizeof(be));
}

}  // namespace

float GetGuestVoDuckScalar() { return g_guest_vo_duck_scalar.load(std::memory_order_relaxed); }
bool IsGuestAudioPaused() { return g_guest_audio_paused.load(std::memory_order_relaxed); }
bool IsAutoVistaAudioActive() { return g_autovista_audio_active.load(std::memory_order_relaxed); }
bool IsDlcVoBankLoaded() { return g_dlc_vo_bank_loaded.load(std::memory_order_relaxed); }

}  // namespace crimson::guest_native

// Verified TU4 CAudioEngine::Update (0x822B87A0, vtable 0x82007D7C).
extern "C" REX_FUNC(__imp__sub_822B87A0);
extern "C" REX_FUNC(sub_822B87A0) {
  crimson::diagnostics::ScopedCpuStage cpu_scope(crimson::diagnostics::CpuStage::kAudioUpdate);
  using namespace crimson::guest_native;
  using namespace crimson::native_audio::fm4_audio;

  const uint32_t engine_addr = ctx.r3.u32;
  if (base && engine_addr >= 0x10000u && engine_addr < 0xE0000000u) {
    const uint8_t paused = base[engine_addr + kAudioEnginePausedU8Ofs];
    g_guest_audio_paused.store(paused != 0u, std::memory_order_relaxed);

    const float duck = ReadGuestF32Direct(base, engine_addr + kAudioEngineVoDuckScalarOfs);
    if (std::isfinite(duck) && duck >= 0.0f && duck <= 1.5f) {
      g_guest_vo_duck_scalar.store(duck, std::memory_order_relaxed);
    }

    const bool want_isolate = REXCVAR_GET(crimson_guest_native_audio_update) &&
                              IsNativeAudioEngineActive() && IsNativeDrivingAudioActive();
    auto rd = [base](uint32_t addr, float& out) -> bool {
      out = ReadGuestF32Direct(base, addr);
      return true;
    };
    auto wr = [base](uint32_t addr, float val) { WriteGuestF32Direct(base, addr, val); };
    {
      std::lock_guard lk(g_isolation_mutex);
      const bool was_iso = g_isolation_state.isolated;
      g_isolation_state.Sync(engine_addr, want_isolate, /*want_isolate_music=*/false, rd, wr);
      if (was_iso != g_isolation_state.isolated) {
        REXLOG_INFO("FM4 M7 CAudioEngine(0x{:08X}) selective driving isolation -> {} "
                    "(MenuSoundFX +1368 & UI/menu +1456..+1468 protected, vo_duck={:.2f})",
                    engine_addr, g_isolation_state.isolated ? "ACTIVE" : "RESTORED",
                    g_guest_vo_duck_scalar.load(std::memory_order_relaxed));
      }
    }
  }
  __imp__sub_822B87A0(ctx, base);
}

// Verified TU4 CCarAudioDeferred::Update (0x82351BB0, droppable r8=0).
// NEVER throttles undroppable 0x82A819D0 or 0x823A6610!
extern "C" REX_FUNC(__imp__sub_82351BB0);
extern "C" REX_FUNC(sub_82351BB0) {
  using namespace crimson::guest_native;
  using namespace crimson::native_audio::fm4_audio;

  const uint64_t idx = g_car_def_update_calls.fetch_add(1u, std::memory_order_relaxed);
  const bool active = REXCVAR_GET(crimson_guest_native_audio_update) &&
                      IsNativeAudioEngineActive() && IsNativeDrivingAudioActive();
  if (ShouldThrottleDeferredAudioUpdate(kFnCarAudioDefUpdate, /*is_droppable_r8_zero=*/true, active,
                                        idx, 4u)) {
    g_car_def_throttled.fetch_add(1u, std::memory_order_relaxed);
    return;
  }
  __imp__sub_82351BB0(ctx, base);
}

// Verified TU4 CAudioManager::LoadAutoVistaProject (0x823CAE18, read-only observer).
extern "C" REX_FUNC(__imp__sub_823CAE18);
extern "C" REX_FUNC(sub_823CAE18) {
  crimson::guest_native::g_autovista_audio_active.store(true, std::memory_order_relaxed);
  REXLOG_INFO("FM4 M7 observer: CAudioManager::LoadAutoVistaProject(0x{:08X}) — Clarkson VO & "
              "Autovista car bank active",
              ctx.r3.u32);
  __imp__sub_823CAE18(ctx, base);
}

// Verified TU4 LoadVoBankDlc (0x823C3308 — loads VO_DLC.fev Porsche Expansion narration).
extern "C" REX_FUNC(__imp__sub_823C3308);
extern "C" REX_FUNC(sub_823C3308) {
  crimson::guest_native::g_dlc_vo_bank_loaded.store(true, std::memory_order_relaxed);
  REXLOG_INFO("FM4 M7 observer: LoadVoBankDlc(0x{:08X}) — VO_DLC.fev active", ctx.r3.u32);
  __imp__sub_823C3308(ctx, base);
}
