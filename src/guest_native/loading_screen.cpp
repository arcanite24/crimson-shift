// FM4 TU4 (4D530910) Loading-Min Skip, Boot-to-Title Copyright/Intro FMV Skip,
// Universal FMV Cancel, and Non-16:9 Hor+ / Backdrop Aspect Adaptation (Wave P5 + Slice R3).
//
// 100% RE-verified FM4 TU4 addresses (config/mod/fm4-symbols.toml):
//   - CLoadingDynamic::Update (vt=0x8202E9C4 [2]): sub_8258EEA0
//       +404 start_ms (be32), +408 min_duration_ms (be32), +416 active (u8)
//   - Boot splash/intro sequencer SubmitSequence (vt[26] +104): sub_8245E3E0
//       r4 = SplashSequenceDesc (8 * 256B SplashItem + be32 count @ +2048);
//       each item: +144 type, +152 fade_in (be f64), +160 duration (be f64),
//       +176 min_watch (be f64), +188 MSVC std::string path
//       (P_STA_Disclaimer.tga 6s, T10_MS_Combined.wmv 15s/12s, Dolby_Corona_Intro.wmv 9s)
//   - CSplash::Update (vt=0x82046AD4 [2]): sub_82601050
//       +472 CStopwatch (be f64 start_sec @ +472), +560 pre_splash_state (be32, -1 = done),
//       +576 legal_hold_flag (u8; loc_82601368 holds 5.0s = 0x4014000000000000)
//   - CSplash::Input  (vt=0x82046AD4 [9]): sub_82617698
//   - CWaitMovie      (vt=0x8201A150): [2]=sub_8246E3C8 Start (+4 state, +40 CWMVMovie*,
//       +44 char[260] path, +304/+305 flags), [4]=sub_8246E538 SetState(4=DONE)

#include "guest_native/loading_screen.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#if !defined(CRIMSON_HOST_TEST_STANDALONE)
#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

#include <rex/cvar.h>
#include <rex/input/input.h>
#include <rex/input/input_system.h>
#include <rex/logging.h>
#include <rex/memory.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>

#include "diagnostics.h"

REXCVAR_DEFINE_BOOL(crimson_shift_loading_screen_minimum, false, "Crimson Shift",
                    "Keep the console minimum time on screen for FM4 loading screens even when "
                    "loading finished sooner")
    .lifecycle(rex::cvar::Lifecycle::kHotReload);

REXCVAR_DEFINE_BOOL(crimson_shift_skip_copyright_screen, true, "Crimson Shift",
                    "Skip the boot copyright and legal pre-splash screen (P_STA_Disclaimer / "
                    "CSplash 0.5s + 5.0s hold timers)")
    .lifecycle(rex::cvar::Lifecycle::kHotReload);

REXCVAR_DEFINE_BOOL(crimson_shift_skip_intro_fmv, true, "Crimson Shift",
                    "Skip opening FMVs (T10_MS_Combined.wmv, Dolby_Corona_Intro.wmv, "
                    "forza_intro.wmv, photosensitive) at boot")
    .lifecycle(rex::cvar::Lifecycle::kHotReload);

REXCVAR_DEFINE_BOOL(crimson_shift_allow_fmv_skip, true, "Crimson Shift",
                    "Allow pressing A, B, Start, Esc, Enter, or Space to skip any playing FMV")
    .lifecycle(rex::cvar::Lifecycle::kHotReload);

REXCVAR_DEFINE_BOOL(crimson_shift_hor_plus, true, "Crimson Shift",
                    "Use Hor+ field-of-view adaptation on non-16:9 displays while keeping "
                    "loading screens and 2D UI aspect-correct")
    .lifecycle(rex::cvar::Lifecycle::kHotReload);

extern "C" {
REX_FUNC(__imp__sub_8258EB10);  // CLoading::Update
REX_FUNC(__imp__sub_8258EEA0);  // CLoadingDynamic::Update
REX_FUNC(__imp__sub_82601050);  // CSplash::Update
REX_FUNC(__imp__sub_82617698);  // CSplash::Input
REX_FUNC(__imp__sub_825E62C0);  // CSplash phase finish helper
REX_FUNC(__imp__sub_825F9480);  // CSplash transition helper
REX_FUNC(__imp__sub_8245E3E0);  // Boot splash sequencer SubmitSequence (vt[26] +104)
REX_FUNC(__imp__sub_8246E3C8);  // CWaitMovie::Start (vt[2])
REX_FUNC(__imp__sub_8246E538);  // CWaitMovie::SetState (vt[4])
}
#endif

namespace crimson::guest_native {
namespace {

constexpr uint32_t kLoadingStateOffset = 352u;
constexpr uint32_t kLoadingCountdownOffset = 360u;
constexpr uint32_t kLoadingMinDurationOffset = 408u;
constexpr uint32_t kLoadingActiveOffset = 416u;
constexpr uint32_t kSplashStopwatchOffset = 472u;
constexpr uint32_t kSplashPhaseStateOffset = 560u;
constexpr uint32_t kSplashLegalHoldFlagOffset = 576u;

constexpr uint32_t kSplashItemStride = 256u;
constexpr uint32_t kSplashMaxItems = 8u;
constexpr uint32_t kSplashItemTypeOffset = 144u;
constexpr uint32_t kSplashItemFadeInOffset = 152u;
constexpr uint32_t kSplashItemDurationOffset = 160u;
constexpr uint32_t kSplashItemMinWatchOffset = 176u;
constexpr uint32_t kSplashItemPathStringOffset = 188u;
constexpr uint32_t kSplashSeqCountOffset = 2048u;

constexpr uint32_t kWaitMovieMoviePtrOffset = 40u;
constexpr uint32_t kWaitMoviePathOffset = 44u;

constexpr uint16_t kSkipPadMask = 0x1000u | 0x2000u | 0x0010u;  // A | B | Start

std::atomic<bool> g_loading_screen_active{false};
std::atomic<uint64_t> g_loading_screen_seq{0};
std::atomic<bool> g_priming_hold{false};
std::mutex g_loading_cb_mutex;
std::function<void()> g_loading_shown_callback;

#if !defined(CRIMSON_HOST_TEST_STANDALONE)
std::atomic<rex::input::InputSystem*> g_boot_input_system{nullptr};

struct ActiveFmvSkipState {
  std::mutex mtx;
  uint32_t active_cwm_va = 0u;
  uint32_t active_wait_va = 0u;
  uint32_t wait_movie_cwm_va = 0u;
  std::string active_path;
  uint16_t prev_pad_buttons = 0u;
  bool prev_key_skip_down = false;
  bool armed = false;
};
ActiveFmvSkipState g_fmv_skip_state;

bool ReadGuestBeF64(uint8_t* base, uint32_t addr, double& out) {
  if (!base || addr < 0x00010000u) return false;
  const uint64_t bits = static_cast<uint64_t>(*rex::memory::GuestPtr<rex::be_u64*>(base, addr));
  std::memcpy(&out, &bits, sizeof(double));
  return std::isfinite(out);
}

void WriteGuestBeF64(uint8_t* base, uint32_t addr, double val) {
  if (!base || addr < 0x00010000u) return;
  uint64_t bits = 0u;
  std::memcpy(&bits, &val, sizeof(double));
  *rex::memory::GuestPtr<rex::be_u64*>(base, addr) = bits;
}

bool ReadGuestCStringSafe(uint8_t* base, uint32_t addr, std::string& out, size_t max_len = 260u) {
  out.clear();
  if (!base || addr < 0x00010000u || addr >= 0xE0000000u) return false;
  const auto* p = rex::memory::GuestPtr<const char*>(base, addr);
  for (size_t i = 0; i < max_len; ++i) {
    const char c = p[i];
    if (c == '\0') return true;
    out.push_back(c);
  }
  return true;
}

bool ReadGuestMsvcStringSafe(uint8_t* base, uint32_t str_addr, std::string& out) {
  out.clear();
  if (!base || str_addr < 0x00010000u || str_addr >= 0xE0000000u) return false;
  const uint32_t len =
      static_cast<uint32_t>(*rex::memory::GuestPtr<rex::be_u32*>(base, str_addr + 16u));
  const uint32_t cap =
      static_cast<uint32_t>(*rex::memory::GuestPtr<rex::be_u32*>(base, str_addr + 20u));
  if (len == 0u || len > 512u || cap > 4096u) return false;
  const uint32_t data_addr =
      (cap >= 16u) ? static_cast<uint32_t>(*rex::memory::GuestPtr<rex::be_u32*>(base, str_addr))
                   : str_addr;
  if (data_addr < 0x00010000u || data_addr >= 0xE0000000u) return false;
  const auto* p = rex::memory::GuestPtr<const char*>(base, data_addr);
  out.assign(p, len);
  return true;
}

void SampleCurrentSkipInputs(uint16_t& pad_buttons, bool& key_skip_down) {
  pad_buttons = 0u;
  key_skip_down = false;
  if (auto* inp = g_boot_input_system.load(std::memory_order_acquire)) {
    rex::input::X_INPUT_STATE st{};
    if (inp->GetState(0u, &st) == 0u) {
      pad_buttons = static_cast<uint16_t>(st.gamepad.buttons);
    }
  }
#if defined(_WIN32)
  key_skip_down = ((GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0) ||
                  ((GetAsyncKeyState(VK_RETURN) & 0x8000) != 0) ||
                  ((GetAsyncKeyState(VK_SPACE) & 0x8000) != 0);
#endif
}
#endif

void NotifyLoadingScreenShown() {
  g_loading_screen_seq.fetch_add(1u, std::memory_order_acq_rel);
  const bool was = g_loading_screen_active.exchange(true, std::memory_order_acq_rel);
  if (!was) {
    std::function<void()> cb;
    {
      std::lock_guard lock(g_loading_cb_mutex);
      cb = g_loading_shown_callback;
    }
    if (cb) cb();
  }
}

std::string LowerAscii(const char* s) {
  std::string out;
  if (!s) return out;
  while (*s) {
    out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(*s++))));
  }
  return out;
}

}  // namespace

float ComputeHorPlusFovY(float authored_fov_y_rad, uint32_t viewport_w, uint32_t viewport_h,
                         bool hor_plus, bool loading_screen_active) {
  if (!std::isfinite(authored_fov_y_rad) || authored_fov_y_rad <= 0.05f ||
      authored_fov_y_rad >= 3.0f || viewport_w == 0u || viewport_h == 0u) {
    return authored_fov_y_rad;
  }
  if (!hor_plus || loading_screen_active) {
    return authored_fov_y_rad;
  }
  constexpr float kRefAspect = 16.0f / 9.0f;
  const float aspect = static_cast<float>(viewport_w) / static_cast<float>(viewport_h);
  if (std::fabs(aspect - kRefAspect) < 1e-3f) {
    return authored_fov_y_rad;
  }
  if (aspect > kRefAspect) {
    return authored_fov_y_rad;
  }
  const float half_tan_y = std::tan(0.5f * authored_fov_y_rad);
  const float half_tan_x = half_tan_y * kRefAspect;
  const float adj_fov_y = 2.0f * std::atan(half_tan_x / std::max(aspect, 0.5f));
  return std::clamp(adj_fov_y, authored_fov_y_rad, 2.4f);
}

AspectViewport ComputeLoadingBackdropViewport(uint32_t window_w, uint32_t window_h,
                                              bool lock_16_9) {
  AspectViewport vp{};
  if (window_w == 0u || window_h == 0u) return vp;
  if (!lock_16_9) {
    vp.x = 0;
    vp.y = 0;
    vp.width = static_cast<int32_t>(window_w);
    vp.height = static_cast<int32_t>(window_h);
    vp.letterboxed_or_pillarboxed = false;
    return vp;
  }
  constexpr double kTargetAspect = 16.0 / 9.0;
  const double win_aspect = static_cast<double>(window_w) / static_cast<double>(window_h);
  if (std::fabs(win_aspect - kTargetAspect) < 1e-3) {
    vp.x = 0;
    vp.y = 0;
    vp.width = static_cast<int32_t>(window_w);
    vp.height = static_cast<int32_t>(window_h);
    vp.letterboxed_or_pillarboxed = false;
    return vp;
  }
  if (win_aspect > kTargetAspect) {
    const int32_t w =
        static_cast<int32_t>(std::lround(static_cast<double>(window_h) * kTargetAspect));
    vp.width = std::clamp(w, 1, static_cast<int32_t>(window_w));
    vp.height = static_cast<int32_t>(window_h);
    vp.x = (static_cast<int32_t>(window_w) - vp.width) / 2;
    vp.y = 0;
    vp.letterboxed_or_pillarboxed = true;
    return vp;
  }
  const int32_t h =
      static_cast<int32_t>(std::lround(static_cast<double>(window_w) / kTargetAspect));
  vp.width = static_cast<int32_t>(window_w);
  vp.height = std::clamp(h, 1, static_cast<int32_t>(window_h));
  vp.x = 0;
  vp.y = (static_cast<int32_t>(window_h) - vp.height) / 2;
  vp.letterboxed_or_pillarboxed = true;
  return vp;
}

bool IsLoadingScreenActive() { return g_loading_screen_active.load(std::memory_order_acquire); }
uint64_t LoadingScreenShownSeq() { return g_loading_screen_seq.load(std::memory_order_acquire); }
void ClearLoadingScreenActive() { g_loading_screen_active.store(false, std::memory_order_release); }

void SetLoadingScreenShownCallback(std::function<void()> callback) {
  std::lock_guard lock(g_loading_cb_mutex);
  g_loading_shown_callback = std::move(callback);
}

bool ShouldSkipIntroFmvPath(const char* path, bool skip_intro_enabled) {
  if (!skip_intro_enabled || !path || !path[0]) return false;
  const std::string low = LowerAscii(path);
  return low.find("t10_ms_combined") != std::string::npos ||
         low.find("dolby_corona_intro") != std::string::npos ||
         low.find("forza_intro") != std::string::npos ||
         low.find("ie_welcome_video") != std::string::npos ||
         low.find("photosensitive") != std::string::npos;
}

bool ShouldSkipIntroFmvPath(const char* path) {
#if !defined(CRIMSON_HOST_TEST_STANDALONE)
  return ShouldSkipIntroFmvPath(path, REXCVAR_GET(crimson_shift_skip_intro_fmv));
#else
  return ShouldSkipIntroFmvPath(path, true);
#endif
}

bool ShouldSkipBootDisclaimerPath(const char* path, bool skip_copyright_enabled) {
  if (!skip_copyright_enabled || !path || !path[0]) return false;
  const std::string low = LowerAscii(path);
  return low.find("p_sta_disclaimer") != std::string::npos ||
         low.find("photosensitive") != std::string::npos ||
         low.find("copyright") != std::string::npos ||
         low.find("legal") != std::string::npos;
}

BootSplashFilterResult FilterBootSplashItems(std::vector<BootSplashItemDesc>& items,
                                             bool skip_copyright, bool skip_intro_fmv,
                                             bool allow_fmv_skip) {
  BootSplashFilterResult res{};
  for (auto& item : items) {
    const bool drop_copy = ShouldSkipBootDisclaimerPath(item.path.c_str(), skip_copyright);
    const bool drop_intro = ShouldSkipIntroFmvPath(item.path.c_str(), skip_intro_fmv);
    if (drop_copy) {
      ++res.skipped_copyright;
      item.fade_in = 0.0;
      item.duration = 0.0;
      item.min_watch = 0.0;
      continue;
    }
    if (drop_intro) {
      ++res.skipped_intro_fmv;
      item.fade_in = 0.0;
      item.duration = 0.0;
      item.min_watch = 0.0;
      continue;
    }
    ++res.kept_count;
    if (allow_fmv_skip && item.type == 2u) {
      item.min_watch = 0.0;
    }
  }
  res.clear_entire_sequence = (!items.empty() && res.kept_count == 0u);
  return res;
}

bool DetectFmvSkipButtonEdge(uint16_t pad_buttons, bool key_skip_down, uint16_t& prev_pad_buttons,
                             bool& prev_key_skip_down) {
  const uint16_t masked = static_cast<uint16_t>(pad_buttons & kSkipPadMask);
  const uint16_t prev_masked = static_cast<uint16_t>(prev_pad_buttons & kSkipPadMask);
  const bool pad_edge = (masked & ~prev_masked) != 0u;
  const bool key_edge = key_skip_down && !prev_key_skip_down;
  prev_pad_buttons = masked;
  prev_key_skip_down = key_skip_down;
  return pad_edge || key_edge;
}

bool ShouldZeroLoadingCountdown(uint32_t state, uint32_t countdown, bool keep_minimum,
                                bool priming_hold) {
  return !keep_minimum && !priming_hold && state == 1u && countdown > 0u;
}

#if !defined(CRIMSON_HOST_TEST_STANDALONE)
void SetBootInputSystem(rex::input::InputSystem* input_system) {
  g_boot_input_system.store(input_system, std::memory_order_release);
}

void OnFmvOpened(uint32_t cwm_va, const std::string& path) {
  uint16_t pad = 0u;
  bool key = false;
  SampleCurrentSkipInputs(pad, key);
  std::lock_guard lock(g_fmv_skip_state.mtx);
  g_fmv_skip_state.active_cwm_va = cwm_va;
  g_fmv_skip_state.active_path = path;
  g_fmv_skip_state.prev_pad_buttons = static_cast<uint16_t>(pad & kSkipPadMask);
  g_fmv_skip_state.prev_key_skip_down = key;
  g_fmv_skip_state.armed = true;
}

void OnWaitMovieStarted(uint32_t wait_va, uint32_t cwm_va) {
  std::lock_guard lock(g_fmv_skip_state.mtx);
  g_fmv_skip_state.active_wait_va = wait_va;
  g_fmv_skip_state.wait_movie_cwm_va = cwm_va;
}

void OnFmvStopped(uint32_t cwm_va) {
  std::lock_guard lock(g_fmv_skip_state.mtx);
  if (g_fmv_skip_state.active_cwm_va == cwm_va || cwm_va == 0u) {
    g_fmv_skip_state.active_cwm_va = 0u;
    g_fmv_skip_state.active_path.clear();
    g_fmv_skip_state.armed = false;
  }
  if (g_fmv_skip_state.wait_movie_cwm_va == cwm_va || cwm_va == 0u) {
    g_fmv_skip_state.active_wait_va = 0u;
    g_fmv_skip_state.wait_movie_cwm_va = 0u;
  }
}

uint32_t FindActiveWaitMovieForCwm(uint32_t cwm_va) {
  std::lock_guard lock(g_fmv_skip_state.mtx);
  if (g_fmv_skip_state.active_wait_va != 0u &&
      (g_fmv_skip_state.wait_movie_cwm_va == cwm_va || g_fmv_skip_state.wait_movie_cwm_va == 0u)) {
    return g_fmv_skip_state.active_wait_va;
  }
  return 0u;
}

bool PollUniversalFmvSkipEdge(uint32_t cwm_va) {
  if (!REXCVAR_GET(crimson_shift_allow_fmv_skip)) return false;
  uint16_t pad = 0u;
  bool key = false;
  SampleCurrentSkipInputs(pad, key);
  std::lock_guard lock(g_fmv_skip_state.mtx);
  if (!g_fmv_skip_state.armed ||
      (g_fmv_skip_state.active_cwm_va != 0u && g_fmv_skip_state.active_cwm_va != cwm_va)) {
    g_fmv_skip_state.active_cwm_va = cwm_va;
    g_fmv_skip_state.prev_pad_buttons = static_cast<uint16_t>(pad & kSkipPadMask);
    g_fmv_skip_state.prev_key_skip_down = key;
    g_fmv_skip_state.armed = true;
    return false;
  }
  return DetectFmvSkipButtonEdge(pad, key, g_fmv_skip_state.prev_pad_buttons,
                                 g_fmv_skip_state.prev_key_skip_down);
}
#endif

}  // namespace crimson::guest_native

#if !defined(CRIMSON_HOST_TEST_STANDALONE)
extern "C" {

// Verified TU4 hook: CLoading::Update (0x8258EB10, vt=0x820274D4 [2]).
// State 1 (loc_8258ED24) holds on a per-frame countdown at *(this + 360) before unloading
// HomeSpace. Zero it immediately when crimson_shift_loading_screen_minimum is false.
REX_FUNC(sub_8258EB10) {
  const uint32_t self = ctx.r3.u32;
  if (self != 0u && base != nullptr) {
    const uint32_t state = static_cast<uint32_t>(
        *rex::memory::GuestPtr<rex::be_u32*>(base, self + crimson::guest_native::kLoadingStateOffset));
    auto* countdown_ptr = rex::memory::GuestPtr<rex::be_u32*>(
        base, self + crimson::guest_native::kLoadingCountdownOffset);
    const uint32_t countdown = static_cast<uint32_t>(*countdown_ptr);
    if (crimson::guest_native::ShouldZeroLoadingCountdown(
            state, countdown, REXCVAR_GET(crimson_shift_loading_screen_minimum),
            crimson::guest_native::g_priming_hold.load(std::memory_order_acquire))) {
      *countdown_ptr = 0u;
    }
  }
  __imp__sub_8258EB10(ctx, base);
}

// Verified TU4 hook: CLoadingDynamic::Update (0x8258EEA0, vt[2]).
// Clears minimum loading screen hold timer (+408) when crimson_shift_loading_screen_minimum
// is false and notifies presentation aspect lock.
REX_FUNC(sub_8258EEA0) {
  const uint32_t self = ctx.r3.u32;
  if (self != 0u && base != nullptr) {
    const uint8_t active =
        *rex::memory::GuestPtr<uint8_t*>(base, self + crimson::guest_native::kLoadingActiveOffset);
    if (active != 0u) {
      crimson::guest_native::NotifyLoadingScreenShown();
      if (!REXCVAR_GET(crimson_shift_loading_screen_minimum) &&
          !crimson::guest_native::g_priming_hold.load(std::memory_order_acquire)) {
        *rex::memory::GuestPtr<rex::be_u32*>(
            base, self + crimson::guest_native::kLoadingMinDurationOffset) = 0u;
      }
    } else {
      crimson::guest_native::ClearLoadingScreenActive();
    }
  }
  __imp__sub_8258EEA0(ctx, base);
}

// Verified TU4 hook: Boot splash sequencer SubmitSequence (0x8245E3E0, vt[26] +104).
// Called virtually by sub_826D51A0 AFTER sub_823F4588 & sub_826D29A0 init so boot init is
// 100% preserved while skipping copyright disclaimers / intro FMVs and unlocking min_watch.
REX_FUNC(sub_8245E3E0) {
  const uint32_t seq_va = ctx.r4.u32;
  if (seq_va != 0u && base != nullptr) {
    const uint32_t raw_count = static_cast<uint32_t>(
        *rex::memory::GuestPtr<rex::be_u32*>(base, seq_va + crimson::guest_native::kSplashSeqCountOffset));
    const uint32_t count = std::min(raw_count, crimson::guest_native::kSplashMaxItems);
    if (count > 0u) {
      std::vector<crimson::guest_native::BootSplashItemDesc> items(count);
      for (uint32_t i = 0; i < count; ++i) {
        const uint32_t item_va = seq_va + i * crimson::guest_native::kSplashItemStride;
        items[i].type = static_cast<uint32_t>(
            *rex::memory::GuestPtr<rex::be_u32*>(base, item_va + crimson::guest_native::kSplashItemTypeOffset));
        crimson::guest_native::ReadGuestBeF64(
            base, item_va + crimson::guest_native::kSplashItemFadeInOffset, items[i].fade_in);
        crimson::guest_native::ReadGuestBeF64(
            base, item_va + crimson::guest_native::kSplashItemDurationOffset, items[i].duration);
        crimson::guest_native::ReadGuestBeF64(
            base, item_va + crimson::guest_native::kSplashItemMinWatchOffset, items[i].min_watch);
        crimson::guest_native::ReadGuestMsvcStringSafe(
            base, item_va + crimson::guest_native::kSplashItemPathStringOffset, items[i].path);
      }

      const bool skip_copy = REXCVAR_GET(crimson_shift_skip_copyright_screen);
      const bool skip_intro = REXCVAR_GET(crimson_shift_skip_intro_fmv);
      const bool allow_skip = REXCVAR_GET(crimson_shift_allow_fmv_skip);
      const auto filt =
          crimson::guest_native::FilterBootSplashItems(items, skip_copy, skip_intro, allow_skip);

      if (filt.skipped_copyright > 0u || filt.skipped_intro_fmv > 0u || allow_skip) {
        // Always pass the sequence into __imp__sub_8245E3E0 with zeroed durations/min_watch
        // on skipped items so CBootSplashManager runs its full completion state machine
        // (sub_8245BF10 -> sub_8246A668 -> sub_82458370) in ~3 ticks instead of skipping init!
        for (uint32_t i = 0; i < count; ++i) {
          const uint32_t item_va = seq_va + i * crimson::guest_native::kSplashItemStride;
          crimson::guest_native::WriteGuestBeF64(
              base, item_va + crimson::guest_native::kSplashItemFadeInOffset, items[i].fade_in);
          crimson::guest_native::WriteGuestBeF64(
              base, item_va + crimson::guest_native::kSplashItemDurationOffset, items[i].duration);
          crimson::guest_native::WriteGuestBeF64(
              base, item_va + crimson::guest_native::kSplashItemMinWatchOffset, items[i].min_watch);
        }
        if (filt.skipped_copyright > 0u || filt.skipped_intro_fmv > 0u) {
          crimson::diagnostics::RecordEvent(
              filt.clear_entire_sequence ? "boot.splash_sequence_skipped"
                                         : "boot.splash_sequence_filtered",
              {{"hook", "sub_8245E3E0"},
               {"kept", std::to_string(filt.kept_count)},
               {"skipped_copyright", std::to_string(filt.skipped_copyright)},
               {"skipped_intro_fmv", std::to_string(filt.skipped_intro_fmv)}});
        }
      }
    }
  }
  __imp__sub_8245E3E0(ctx, base);
}

// Verified TU4 hook: CSplash::Update (0x82601050, vt[2]).
// Bypasses BOTH the 0.5 s pre-splash phase (*(this+560) != -1) AND the 5.0 s legal/copyright
// hold timer at loc_82601368 (*(this+576) != 0, 0x4014000000000000) without tripping the 20.0 s
// attract-mode idle timer at loc_8260116C.
REX_FUNC(sub_82601050) {
  const uint32_t self = ctx.r3.u32;
  if (REXCVAR_GET(crimson_shift_skip_copyright_screen) && self != 0u && base != nullptr) {
    auto* phase_ptr = rex::memory::GuestPtr<rex::be<int32_t>*>(
        base, self + crimson::guest_native::kSplashPhaseStateOffset);
    const int32_t phase = static_cast<int32_t>(*phase_ptr);
    if (phase != -1) {
      const uint64_t saved_lr = ctx.lr;
      ctx.r3.u64 = self;
      __imp__sub_825E62C0(ctx, base);
      ctx.r3.u64 = self;
      ctx.r4.u64 = static_cast<uint32_t>(phase);
      __imp__sub_825F9480(ctx, base);
      *phase_ptr = -1;
      ctx.lr = saved_lr;
      crimson::diagnostics::RecordEvent("boot.copyright_skipped",
                                        {{"hook", "sub_82601050"}, {"phase", std::to_string(phase)}});
      return;
    }
    const uint8_t legal_hold = *rex::memory::GuestPtr<uint8_t*>(
        base, self + crimson::guest_native::kSplashLegalHoldFlagOffset);
    if (legal_hold != 0u) {
      double sw_start = 0.0;
      if (crimson::guest_native::ReadGuestBeF64(
              base, self + crimson::guest_native::kSplashStopwatchOffset, sw_start)) {
        // Rewind by 6.0 s so loc_82601368 (> 5.0 s) completes cleanly on this tick while
        // staying strictly below loc_8260116C (> 20.0 s attract-mode timeout).
        crimson::guest_native::WriteGuestBeF64(
            base, self + crimson::guest_native::kSplashStopwatchOffset, sw_start - 6.0);
        crimson::diagnostics::RecordEvent("boot.copyright_hold_skipped", {{"hook", "sub_82601050"}});
      }
    }
  }
  __imp__sub_82601050(ctx, base);
}

// Verified TU4 hook: CSplash::Input (0x82617698, vt[9]).
// Ensures CSplash pre-splash phase never gates input under skip_copyright_screen.
REX_FUNC(sub_82617698) {
  const uint32_t self = ctx.r3.u32;
  if (REXCVAR_GET(crimson_shift_skip_copyright_screen) && self != 0u && base != nullptr) {
    auto* phase_ptr = rex::memory::GuestPtr<rex::be<int32_t>*>(
        base, self + crimson::guest_native::kSplashPhaseStateOffset);
    const int32_t phase = static_cast<int32_t>(*phase_ptr);
    if (phase != -1) {
      const uint64_t saved_r3 = ctx.r3.u64;
      const uint64_t saved_r4 = ctx.r4.u64;
      const uint64_t saved_lr = ctx.lr;
      ctx.r3.u64 = self;
      __imp__sub_825E62C0(ctx, base);
      ctx.r3.u64 = self;
      ctx.r4.u64 = static_cast<uint32_t>(phase);
      __imp__sub_825F9480(ctx, base);
      *phase_ptr = -1;
      ctx.r3.u64 = saved_r3;
      ctx.r4.u64 = saved_r4;
      ctx.lr = saved_lr;
    }
  }
  __imp__sub_82617698(ctx, base);
}

// Verified TU4 hook: CWaitMovie::Start (0x8246E3C8, vt=0x8201A150 [2]).
// Skips intro FMVs cleanly by invoking CWaitMovie::SetState(self, 4=DONE) instead of setting
// state=2 with a failed Open(), and registers active CWaitMovie instances for universal skip.
REX_FUNC(sub_8246E3C8) {
  const uint32_t self = ctx.r3.u32;
  if (self != 0u && base != nullptr) {
    std::string path;
    crimson::guest_native::ReadGuestCStringSafe(
        base, self + crimson::guest_native::kWaitMoviePathOffset, path);
    if (crimson::guest_native::ShouldSkipIntroFmvPath(path.c_str())) {
      const uint64_t saved_lr = ctx.lr;
      ctx.r3.u64 = self;
      ctx.r4.u64 = 4u;  // DONE
      __imp__sub_8246E538(ctx, base);
      ctx.lr = saved_lr;
      crimson::diagnostics::RecordEvent("boot.intro_fmv_skipped",
                                        {{"hook", "sub_8246E3C8"}, {"path", path}});
      return;
    }
    const uint32_t cwm_va = static_cast<uint32_t>(
        *rex::memory::GuestPtr<rex::be_u32*>(base, self + crimson::guest_native::kWaitMovieMoviePtrOffset));
    crimson::guest_native::OnWaitMovieStarted(self, cwm_va);
  }
  __imp__sub_8246E3C8(ctx, base);
}

}  // extern "C"
#endif  // !CRIMSON_HOST_TEST_STANDALONE
