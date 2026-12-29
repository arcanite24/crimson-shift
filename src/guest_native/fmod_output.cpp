// Crimson Shift - Verified FM4 TU4 FMOD output mix & post-mix WAV capture (Wave 4 M7).
//
// Uses ShiftGlue's HostFrameSource::FilterGuestFrame hook to additively mix native
// ForzaTech driving audio onto FL/FR (preserving guest 6ch UI4 clicks, 3-2-1 countdown,
// Rewind SFX, and Clarkson/DLC VO 100% intact!), or crossfade/replace all 6ch during
// native FMV playback. Also supports deterministic post-mix 48 kHz stereo PCM16 WAV
// capture (`crimson_audio_dump_wav`) for BS.1770 LUFS & pop/click sanity verification.

#include "guest_native/guest_native.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <vector>

#include <rex/audio/host_frame_source.h>
#include <rex/cvar.h>
#include <rex/logging.h>

#include "diagnostics/pcm_ring_buffer.h"
#include "native_audio/fm4_audio_policy.h"

REXCVAR_DEFINE_BOOL(crimson_guest_native_fmod_output, true, "Crimson Shift",
                    "Enable verified native FMOD output mix for FM4 TU4 (default: true)")
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
REXCVAR_DEFINE_STRING(crimson_audio_dump_wav, "", "Crimson Shift",
                      "Optional path to write post-mix 48 kHz stereo PCM16 WAV for M7 audit")
    .lifecycle(rex::cvar::Lifecycle::kRequiresRestart);

namespace crimson::guest_native {
namespace {

std::mutex g_audio_source_mutex;
NativeAudioPullFn g_fmv_audio_fn = nullptr;
void* g_fmv_audio_user = nullptr;
NativeAudioPullFn g_engine_audio_fn = nullptr;
void* g_engine_audio_user = nullptr;
std::atomic<bool> g_driving_audio_active{false};
std::atomic<bool> g_vo_passthrough{false};
std::atomic<uint64_t> g_blocks_filtered{0};
std::atomic<uint64_t> g_blocks_mixed_native{0};
std::atomic<bool> g_session_xenos_tap_enabled{true};
diagnostics::LockFreePcmRing g_xenos_pcm_ring{480000u, 48000u};

constexpr uint32_t kWavSampleRate = 48000u;
constexpr uint32_t kMaxDumpSamplesStereo = kWavSampleRate * 180u;  // 3 min cap (~34 MB)
std::mutex g_wav_mutex;
std::vector<int16_t> g_wav_pcm16;
bool g_wav_flushed = false;

void RecordPostMixStereoBlock(const uint32_t* guest_6ch_be, uint32_t frames) {
  const std::string dump_path = REXCVAR_GET(crimson_audio_dump_wav);
  if (dump_path.empty() || !guest_6ch_be || frames == 0u) return;

  std::lock_guard lk(g_wav_mutex);
  if (g_wav_flushed) return;
  if (g_wav_pcm16.size() / 2u + frames > kMaxDumpSamplesStereo) return;
  const size_t base = g_wav_pcm16.size();
  g_wav_pcm16.resize(base + size_t(frames) * 2u);
  const uint32_t* ch0 = guest_6ch_be;
  const uint32_t* ch1 = guest_6ch_be + frames;
  for (uint32_t i = 0u; i < frames; ++i) {
    const float l = std::clamp(native_audio::fm4_audio::ReadBeFloat(ch0[i]), -1.0f, 1.0f);
    const float r = std::clamp(native_audio::fm4_audio::ReadBeFloat(ch1[i]), -1.0f, 1.0f);
    g_wav_pcm16[base + size_t(i) * 2u + 0u] = static_cast<int16_t>(std::lrintf(l * 32767.0f));
    g_wav_pcm16[base + size_t(i) * 2u + 1u] = static_cast<int16_t>(std::lrintf(r * 32767.0f));
  }
}

class CrimsonAudioFrameSource final : public rex::audio::HostFrameSource {
 public:
  bool Accepts(uint32_t /*callback*/, uint32_t /*callback_arg*/) override { return true; }

  // Keep guest XAudio render-driver callback pumping every block so 6ch guest UI4 clicks,
  // 3-2-1 countdown, Rewind SFX, and Clarkson/DLC VO run with 0 XMA stalls.
  bool BuildFrame(uint32_t* /*frame*/) override { return false; }

  void FilterGuestFrame(uint32_t* frame) override {
    if (!frame) return;
    constexpr uint32_t kFrames = rex::audio::kRenderFrameChannelSamples;
    g_blocks_filtered.fetch_add(1u, std::memory_order_relaxed);
    if (g_session_xenos_tap_enabled.load(std::memory_order_relaxed)) {
      g_xenos_pcm_ring.PushPlanarBe(frame, frame + kFrames, kFrames);
    }

    if (REXCVAR_GET(crimson_guest_native_fmod_output)) {
      NativeAudioPullFn fmv_fn = nullptr;
      void* fmv_user = nullptr;
      NativeAudioPullFn eng_fn = nullptr;
      void* eng_user = nullptr;
      {
        std::lock_guard lk(g_audio_source_mutex);
        fmv_fn = g_fmv_audio_fn;
        fmv_user = g_fmv_audio_user;
        eng_fn = g_engine_audio_fn;
        eng_user = g_engine_audio_user;
      }

      float native_lr[kFrames * 2u]{};
      if (fmv_fn) {
        const int got = fmv_fn(fmv_user, native_lr, int(kFrames));
        if (got > 0) {
          native_audio::fm4_audio::MixNativeStereoIntoGuestPlanar6ChBe(
              frame, native_lr, kFrames, /*replace_all_6ch=*/true, 1.0f);
          g_blocks_mixed_native.fetch_add(1u, std::memory_order_relaxed);
        }
      } else if (eng_fn && g_driving_audio_active.load(std::memory_order_acquire)) {
        const int got = eng_fn(eng_user, native_lr, int(kFrames));
        if (got > 0) {
          // Additive stereo mix onto FL/FR (ch0/ch1), preserving guest 6ch UI4/VO/3-2-1/Rewind!
          native_audio::fm4_audio::MixNativeStereoIntoGuestPlanar6ChBe(
              frame, native_lr, kFrames, /*replace_all_6ch=*/false, 1.0f);
          g_blocks_mixed_native.fetch_add(1u, std::memory_order_relaxed);
        }
      }
    }

    RecordPostMixStereoBlock(frame, kFrames);
  }
};

CrimsonAudioFrameSource g_frame_source;
std::atomic<bool> g_frame_source_installed{false};

}  // namespace

void InstallAudioFrameSource() {
  if (!g_frame_source_installed.exchange(true, std::memory_order_acq_rel)) {
    rex::audio::SetHostFrameSource(&g_frame_source);
    REXLOG_INFO("FM4 M7 audio HostFrameSource installed (fmod_output={}, dump_wav='{}')",
                REXCVAR_GET(crimson_guest_native_fmod_output), REXCVAR_GET(crimson_audio_dump_wav));
  }
}

void SetNativeFmvAudioSource(NativeAudioPullFn fn, void* user) {
  InstallAudioFrameSource();
  std::lock_guard lock(g_audio_source_mutex);
  g_fmv_audio_fn = fn;
  g_fmv_audio_user = user;
}

bool IsNativeFmvAudioActive() {
  std::lock_guard lock(g_audio_source_mutex);
  return g_fmv_audio_fn != nullptr;
}

void SetNativeAudioEngineSource(NativeAudioPullFn fn, void* user) {
  InstallAudioFrameSource();
  std::lock_guard lock(g_audio_source_mutex);
  g_engine_audio_fn = fn;
  g_engine_audio_user = user;
}

bool IsNativeAudioEngineActive() {
  std::lock_guard lock(g_audio_source_mutex);
  return g_engine_audio_fn != nullptr;
}

void SetNativeDrivingAudioActive(bool active) {
  g_driving_audio_active.store(active, std::memory_order_release);
}

bool IsNativeDrivingAudioActive() {
  return g_driving_audio_active.load(std::memory_order_acquire);
}

int32_t GetGuestRadioStation(int32_t* out_off_index) {
  if (out_off_index) *out_off_index = -1;
  return -1;
}

void SetGuestVoPassthroughActive(bool active) {
  g_vo_passthrough.store(active, std::memory_order_relaxed);
}

bool IsGuestVoPassthroughActive() { return g_vo_passthrough.load(std::memory_order_relaxed); }

bool IsGuestVoSpeechEnergyActive() { return GetGuestVoDuckScalar() < 0.95f; }

void FlushAudioDumpWav() {
  const std::string dump_path = REXCVAR_GET(crimson_audio_dump_wav);
  if (dump_path.empty()) return;

  std::vector<int16_t> pcm;
  {
    std::lock_guard lk(g_wav_mutex);
    if (g_wav_flushed) return;
    g_wav_flushed = true;
    pcm.swap(g_wav_pcm16);
  }
  const std::filesystem::path out_path(dump_path);
  std::error_code ec;
  if (!out_path.parent_path().empty()) {
    std::filesystem::create_directories(out_path.parent_path(), ec);
  }
  std::ofstream f(out_path, std::ios::binary | std::ios::trunc);
  if (!f) {
    REXLOG_WARN("FM4 M7 audio WAV dump failed to open '{}'", dump_path);
    return;
  }
  const uint32_t data_bytes = static_cast<uint32_t>(pcm.size() * sizeof(int16_t));
  const uint32_t riff_size = 36u + data_bytes;
  const uint16_t audio_fmt = 1u;   // PCM
  const uint16_t channels = 2u;    // Stereo FL/FR
  const uint32_t sample_rate = kWavSampleRate;
  const uint32_t byte_rate = sample_rate * channels * sizeof(int16_t);
  const uint16_t block_align = channels * sizeof(int16_t);
  const uint16_t bits_per_sample = 16u;
  const uint32_t fmt_size = 16u;

  f.write("RIFF", 4);
  f.write(reinterpret_cast<const char*>(&riff_size), 4);
  f.write("WAVE", 4);
  f.write("fmt ", 4);
  f.write(reinterpret_cast<const char*>(&fmt_size), 4);
  f.write(reinterpret_cast<const char*>(&audio_fmt), 2);
  f.write(reinterpret_cast<const char*>(&channels), 2);
  f.write(reinterpret_cast<const char*>(&sample_rate), 4);
  f.write(reinterpret_cast<const char*>(&byte_rate), 4);
  f.write(reinterpret_cast<const char*>(&block_align), 2);
  f.write(reinterpret_cast<const char*>(&bits_per_sample), 2);
  f.write("data", 4);
  f.write(reinterpret_cast<const char*>(&data_bytes), 4);
  if (!pcm.empty()) {
    f.write(reinterpret_cast<const char*>(pcm.data()), data_bytes);
  }
  f.flush();
  REXLOG_INFO("FM4 M7 audio WAV dumped: '{}' ({:.2f}s, {} stereo samples, blocks_filtered={}, "
              "blocks_mixed_native={})",
              dump_path, double(pcm.size() / 2u) / double(kWavSampleRate), pcm.size() / 2u,
              g_blocks_filtered.load(std::memory_order_relaxed),
              g_blocks_mixed_native.load(std::memory_order_relaxed));
}

void SetSessionXenosAudioTapEnabled(bool enabled) {
  g_session_xenos_tap_enabled.store(enabled, std::memory_order_release);
}

uint32_t CopyRecentXenosPcm(float* out_interleaved_lr, uint32_t max_frames,
                            uint32_t* out_sample_rate) {
  return g_xenos_pcm_ring.CopyRecent(out_interleaved_lr, max_frames, out_sample_rate);
}

}  // namespace crimson::guest_native
