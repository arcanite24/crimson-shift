#pragma once

#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace crimson::diagnostics {

// Lock-free per-frame CPU hook stages accumulated directly from guest hooks
// and bridge threads. Zero overhead (single relaxed atomic load) when disabled.
enum class CpuStage : uint8_t {
  kSimStep = 0,
  kUiUpdate = 1,
  kAudioUpdate = 2,
  kSceneCull = 3,
  kSqlQuery = 4,
  kStreamingIo = 5,
  kUi4Record = 6,
  kCount = 7,
};

enum class CpuMetricId : uint8_t {
  kTotalFrame = 0,
  kPresent,
  kSimStep,
  kUiUpdate,
  kAudioUpdate,
  kSceneCull,
  kSqlQuery,
  kStreamingIo,
  kCaptureGuest,
  kMutexWait,
  kLiverySync,
  kUi4Record,
  kNativeTotal,
  kTodLut,
  kStreamPoll,
  kCarDrain,
  kWorldLife,
  kHudBuild,
  kVkRecord,
  kCount,
};

struct CaptureGuestSubTimings {
  float cars_ms = 0.0f;
  float anim_ms = 0.0f;
  float part_ms = 0.0f;
  float skid_ms = 0.0f;
  float smash_ms = 0.0f;
  float oids_ms = 0.0f;
  float hud_ms = 0.0f;
  float audio_ms = 0.0f;
};

struct CpuProfilerWorldContext {
  double world_pos[3]{};
  bool has_world_pos = false;
  uint32_t world_chunks = 0u;
  uint32_t loaded_cars = 0u;
  uint32_t prop_count = 0u;
  uint32_t draw_count = 0u;
  uint32_t resident_draws = 0u;
  uint32_t upload_queue = 0u;
  CaptureGuestSubTimings capture_sub{};
};

struct CpuProfileFrame {
  uint64_t frame_seq = 0u;
  int64_t timestamp_us = 0;
  bool native_active = false;

  float total_frame_ms = 0.0f;
  float present_ms = 0.0f;

  // Guest PPC / native hook stages
  float sim_step_ms = 0.0f;
  float ui_update_ms = 0.0f;
  float audio_update_ms = 0.0f;
  float scene_cull_ms = 0.0f;
  float sql_query_ms = 0.0f;
  uint32_t sql_query_count = 0u;
  float streaming_io_ms = 0.0f;

  // Bridge handoff stages
  float capture_guest_ms = 0.0f;
  float mutex_wait_ms = 0.0f;
  float livery_sync_ms = 0.0f;
  float ui4_record_ms = 0.0f;
  CaptureGuestSubTimings capture_sub{};

  // Native ForzaTech CPU sub-stages
  float tod_lut_ms = 0.0f;
  float stream_poll_ms = 0.0f;
  float car_drain_ms = 0.0f;
  float world_life_ms = 0.0f;
  float hud_build_ms = 0.0f;
  float vk_record_ms = 0.0f;
  float total_native_cpu_ms = 0.0f;

  // Scene / world correlation
  double world_pos[3]{};
  bool has_world_pos = false;
  uint32_t world_chunks = 0u;
  uint32_t loaded_cars = 0u;
  uint32_t prop_count = 0u;
  uint32_t draw_count = 0u;
  uint32_t resident_draws = 0u;
  uint32_t upload_queue = 0u;

  char top_thread_name[48]{};
  float top_thread_ms = 0.0f;
};

struct CpuStageStats {
  float last_ms = 0.0f;
  float avg_ms = 0.0f;
  float p95_ms = 0.0f;
  float max_ms = 0.0f;
  float peak_hold_ms = 0.0f;
};

struct CpuSpikeEntry {
  CpuProfileFrame frame{};
  int64_t recorded_ns = 0;
  char dominant_stage[32]{};
  float dominant_ms = 0.0f;
};

struct CpuProfilerSummary {
  bool enabled = false;
  bool has_data = false;
  uint64_t total_frames = 0u;
  uint32_t window_frames = 0u;
  uint64_t spike_count = 0u;
  double spike_threshold_ms = 16.6;
  int64_t now_ns = 0;
  CpuProfileFrame latest{};
  std::array<CpuStageStats, size_t(CpuMetricId::kCount)> metrics{};
  char dominant_stage[32]{};
  float dominant_p95_ms = 0.0f;
  uint32_t worst_spike_count = 0u;
  std::array<CpuSpikeEntry, 16> worst_spikes{};
  std::string last_dump_path;
};

const char* CpuMetricName(CpuMetricId id) noexcept;
const char* CpuMetricJsonKey(CpuMetricId id) noexcept;
float CpuFrameMetricValue(const CpuProfileFrame& f, CpuMetricId id) noexcept;
void ClassifyDominantCpuStage(const CpuProfileFrame& f, char out_name[32],
                              float& out_ms) noexcept;

// Pure, host-testable aggregation & serialization core (120-frame rolling window,
// peak hold, worst-16 spike tracker, JSON + CSV report writer).
class CpuProfilerCore {
 public:
  static constexpr size_t kWindowSize = 120u;
  static constexpr size_t kMaxWorstSpikes = 16u;

  void SetEnabled(bool enabled) noexcept { enabled_ = enabled; }
  bool IsEnabled() const noexcept { return enabled_; }

  void Reset() noexcept;
  void ResetPeaks() noexcept;

  // Returns true if frame was classified as a spike (>= spike_threshold_ms after warmup).
  bool PushFrame(const CpuProfileFrame& frame, double spike_threshold_ms, int64_t now_ns,
                 uint64_t warmup_frames = 0u) noexcept;

  CpuProfilerSummary ComputeSummary(double spike_threshold_ms, int64_t now_ns) const;

  std::string SerializeReportJson(double spike_threshold_ms, int64_t now_ns,
                                  std::string_view reason) const;
  std::string SerializeReportCsv() const;

  bool WriteReportFiles(const std::filesystem::path& logs_dir, double spike_threshold_ms,
                        int64_t now_ns, std::string_view reason,
                        std::string* out_json_path = nullptr,
                        std::string* out_csv_path = nullptr) const;

  uint64_t TotalFrames() const noexcept { return total_frames_; }
  uint64_t SpikeCount() const noexcept { return spike_count_; }

 private:
  bool enabled_ = false;
  std::array<CpuProfileFrame, kWindowSize> ring_{};
  size_t ring_head_ = 0u;
  uint64_t total_frames_ = 0u;
  uint64_t spike_count_ = 0u;
  std::array<float, size_t(CpuMetricId::kCount)> peak_hold_{};
  std::vector<CpuSpikeEntry> worst_spikes_;
};

namespace detail {
extern std::atomic<bool> g_cpu_profiler_enabled;
extern std::array<std::atomic<int64_t>, size_t(CpuStage::kCount)> g_cpu_stage_ns;
extern std::atomic<uint32_t> g_cpu_sql_query_count;
}  // namespace detail

inline bool IsCpuProfilerEnabled() noexcept {
  return detail::g_cpu_profiler_enabled.load(std::memory_order_relaxed);
}

inline int64_t CpuProfilerSteadyNowNs() noexcept {
  return std::chrono::duration_cast<std::chrono::nanoseconds>(
             std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

inline void AddCpuStageDurationNs(CpuStage stage, int64_t ns) noexcept {
  if (ns > 0 && IsCpuProfilerEnabled()) {
    detail::g_cpu_stage_ns[size_t(stage)].fetch_add(ns, std::memory_order_relaxed);
  }
}

inline void NoteCpuSqlQuery() noexcept {
  if (IsCpuProfilerEnabled()) {
    detail::g_cpu_sql_query_count.fetch_add(1u, std::memory_order_relaxed);
  }
}

// Zero-overhead RAII stage timer (single relaxed atomic check when profiler is OFF).
class ScopedCpuStage {
 public:
  explicit ScopedCpuStage(CpuStage stage) noexcept : stage_(stage) {
    if (IsCpuProfilerEnabled()) {
      start_ns_ = CpuProfilerSteadyNowNs();
    }
  }
  ~ScopedCpuStage() noexcept {
    if (start_ns_ != 0) {
      const int64_t delta = CpuProfilerSteadyNowNs() - start_ns_;
      if (delta > 0) {
        detail::g_cpu_stage_ns[size_t(stage_)].fetch_add(delta, std::memory_order_relaxed);
      }
    }
  }
  ScopedCpuStage(const ScopedCpuStage&) = delete;
  ScopedCpuStage& operator=(const ScopedCpuStage&) = delete;

 private:
  CpuStage stage_;
  int64_t start_ns_ = 0;
};

// Runtime integration API (implemented in cpu_profiler.cpp when built in full app).
void InstallCpuProfiler();
void UninstallCpuProfiler();
void FlushCpuProfilerOnShutdown();
void SetCpuProfilerEnabled(bool enabled);
void ToggleCpuProfiler();
void ResetCpuProfilerPeaks();
void RequestCpuProfilerDump(const char* reason);
std::string LastCpuProfilerDumpPath();
void PublishCpuProfilerWorldContext(const CpuProfilerWorldContext& ctx);
void RecordCpuProfilerFrame(CpuProfileFrame& frame);
bool GetCpuProfilerSummary(CpuProfilerSummary& out);

}  // namespace crimson::diagnostics
