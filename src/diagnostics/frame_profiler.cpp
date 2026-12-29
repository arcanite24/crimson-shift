#include "diagnostics/frame_profiler.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iomanip>
#include <sstream>
#include <string>
#include <vector>

#if !defined(CRIMSON_HOST_TEST_STANDALONE)
#include <atomic>
#include <condition_variable>
#include <deque>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <optional>
#include <thread>

#include <fmt/format.h>
#include <imgui.h>
#include <rex/cvar.h>
#include <rex/logging/macros.h>
#include <rex/perf/counter.h>
#include <rex/ui/overlay/debug_overlay.h>

#include "diagnostics.h"
#include "diagnostics/cpu_profiler.h"
#include "hitch_sampler.h"

REXCVAR_DEFINE_BOOL(
    crimson_perf_trace, false, "Perf",
    "Enable continuous CPU/GPU frame profiling and automatic Perfetto/Chrome JSON hitch trace "
    "dumps to <state_root>/logs/traces/")
    .lifecycle(rex::cvar::Lifecycle::kHotReload);

REXCVAR_DEFINE_DOUBLE(
    crimson_hitch_threshold_ms, 25.0, "Perf",
    "Frame duration threshold (ms) above which a hitch is classified, logged to perf.hitch, "
    "displayed in F3, and (with crimson_perf_trace) dumped as a Perfetto JSON trace")
    .range(8.0, 500.0)
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
#endif

namespace crimson::diagnostics {
namespace {

std::string JsonEscape(std::string_view s) {
  std::string out;
  out.reserve(s.size() + 8);
  for (char c : s) {
    if (c == '\\') out += "\\\\";
    else if (c == '"') out += "\\\"";
    else if (c == '\n') out += "\\n";
    else if (c == '\r') out += "\\r";
    else if (c == '\t') out += "\\t";
    else if (static_cast<unsigned char>(c) >= 0x20u) out.push_back(c);
  }
  return out;
}

}  // namespace

std::string ClassifyHitchCulprit(const ProfilerFrameSnapshot& r, double threshold_ms,
                                 const std::string& top_pass) {
  if (r.mutex_wait_ms > 5.0f) return "native_mutex_wait";
  if (r.livery_sync_ms > 5.0f) return "native_livery_sync";
  if (r.stream_poll_ms > 5.0f) return "native_stream_swap";
  if (r.car_drain_ms > 5.0f) return "native_car_upload";
  if (r.world_life_ms > 5.0f) return "native_world_life";
  if (r.vk_record_ms > 6.0f) return "native_vk_record";
  if (r.native_record_stall_ms > 6.0f || r.native_cpu_total_ms > 8.0f) {
    return "native_record_stall";
  }
  if (r.crit_region_ms > 6.0f) return "critical_region";
  if (r.file_io_ms + r.lzx_ms > 6.0f) return "file_io_lzx";
  if (r.gpu_wait_only_ms > 8.0f) return "gpu_fence_wait";
  if (r.xenos_decode_cpu_ms > 8.0f) return "xenos_decode";
  if (r.xenos_record_busy_ms > 8.0f) return "xenos_record";
  if (r.xenos_submit_busy_ms > 8.0f) return "xenos_submit";
  if (double(r.total_gpu_ms) > threshold_ms * 0.65) {
    if (r.native_scene_gpu_ms >= r.xenos_hud_gpu_ms && !top_pass.empty()) {
      return "native_gpu:" + top_pass;
    }
    return r.native_scene_gpu_ms >= r.xenos_hud_gpu_ms ? "native_gpu" : "xenos_gpu";
  }
  if (r.title_fence_wait_ms > 8.0f) return "title_gpu_fence_wait";
  if (r.thread_count > 0u && r.threads[0].cpu_ms > 6.0f && r.threads[0].name[0]) {
    return std::string("thread:") + r.threads[0].name;
  }
  return "os_preempt_or_present";
}

std::string FormatPerfettoTraceJson(const std::vector<ProfilerFrameSnapshot>& frames) {
  std::ostringstream out;
  out << std::fixed << std::setprecision(2);
  out << "{\"displayTimeUnit\":\"ms\",\"traceEvents\":[\n";
  out << "{\"ph\":\"M\",\"pid\":1,\"tid\":1,\"name\":\"process_name\",\"args\":{\"name\":\"CPU Frame & Guest\"}},\n";
  out << "{\"ph\":\"M\",\"pid\":2,\"tid\":1,\"name\":\"process_name\",\"args\":{\"name\":\"Native ForzaTech CPU\"}},\n";
  out << "{\"ph\":\"M\",\"pid\":3,\"tid\":1,\"name\":\"process_name\",\"args\":{\"name\":\"ShiftGlue Xenos CPU\"}},\n";
  out << "{\"ph\":\"M\",\"pid\":4,\"tid\":1,\"name\":\"process_name\",\"args\":{\"name\":\"GPU Passes\"}},\n";
  out << "{\"ph\":\"M\",\"pid\":5,\"tid\":1,\"name\":\"process_name\",\"args\":{\"name\":\"Host Thread CPU\"}}\n";

  auto emit_dur = [&](int pid, int tid, const char* name, int64_t ts_us, float dur_ms,
                      const std::string& extra_args = {}) {
    if (dur_ms <= 0.001f) return;
    const int64_t dur_us = std::max<int64_t>(1, int64_t(double(dur_ms) * 1000.0));
    out << ",{\"ph\":\"X\",\"pid\":" << pid << ",\"tid\":" << tid << ",\"name\":\""
        << JsonEscape(name) << "\",\"ts\":" << ts_us << ",\"dur\":" << dur_us;
    if (!extra_args.empty()) out << ",\"args\":{" << extra_args << "}";
    out << "}\n";
  };

  for (const ProfilerFrameSnapshot& f : frames) {
    const int64_t ts = f.timestamp_us;
    std::ostringstream fargs;
    fargs << "\"seq\":" << f.frame_seq << ",\"native\":" << (f.native_active ? 1 : 0)
          << ",\"draws\":" << f.draw_calls << ",\"decoded\":" << f.decoded_draws
          << ",\"renderings\":" << f.renderings;
    emit_dur(1, 1, "Frame", ts, f.frame_ms, fargs.str());
    emit_dur(1, 2, "CaptureGuestScene", ts, f.capture_guest_ms);
    emit_dur(1, 3, "CriticalRegionBlocked", ts, f.crit_region_ms);
    emit_dur(1, 4, "FileIO_LZX", ts, f.file_io_ms + f.lzx_ms);
    emit_dur(1, 5, "TitleGpuFenceWait", ts, f.title_fence_wait_ms);

    int64_t cur = ts;
    auto emit_seq = [&](const char* name, float ms) {
      if (ms <= 0.001f) return;
      emit_dur(2, 1, name, cur, ms);
      cur += std::max<int64_t>(1, int64_t(double(ms) * 1000.0));
    };
    emit_seq("MutexWait", f.mutex_wait_ms);
    emit_seq("LiverySync", f.livery_sync_ms);
    emit_seq("ToD_LUT", f.tod_lut_ms);
    emit_seq("StreamPoll", f.stream_poll_ms);
    emit_seq("CarDrain", f.car_drain_ms);
    emit_seq("WorldLife", f.world_life_ms);
    emit_seq("HudBuild", f.hud_build_ms);
    emit_seq("VkRecord", f.vk_record_ms);

    emit_dur(3, 1, "XenosDecoderCPU", ts, f.xenos_decode_cpu_ms);
    emit_dur(3, 2, "XenosRecorderBusy", ts, f.xenos_record_busy_ms);
    emit_dur(3, 3, "XenosSubmissionBusy", ts, f.xenos_submit_busy_ms);
    emit_dur(3, 4, "GpuThreadFenceWait", ts, f.gpu_fence_wait_ms);

    emit_dur(4, 1, "TotalGPU", ts, f.total_gpu_ms);
    emit_dur(4, 2, "NativeSceneGPU", ts, f.native_scene_gpu_ms);
    emit_dur(4, 3, "XenosHudGPU", ts, f.xenos_hud_gpu_ms);
    int64_t gcur = ts;
    for (uint32_t pi = 0; pi < f.gpu_pass_count && pi < 16u; ++pi) {
      const float pms = f.gpu_passes[pi].gpu_ms;
      if (pms <= 0.001f) continue;
      emit_dur(4, 4, f.gpu_passes[pi].name, gcur, pms);
      gcur += std::max<int64_t>(1, int64_t(double(pms) * 1000.0));
    }

    for (uint32_t ti = 0; ti < f.thread_count && ti < 8u; ++ti) {
      emit_dur(5, int(ti + 1), f.threads[ti].name, ts, f.threads[ti].cpu_ms,
               "\"tid\":" + std::to_string(f.threads[ti].tid));
    }

    if (f.is_hitch) {
      out << ",{\"ph\":\"i\",\"s\":\"g\",\"pid\":1,\"tid\":1,\"name\":\"HITCH: "
          << JsonEscape(f.culprit) << "\",\"ts\":" << ts << ",\"args\":{\"frame_ms\":"
          << f.frame_ms << ",\"gpu_ms\":" << f.total_gpu_ms << ",\"stack\":\""
          << JsonEscape(f.hitch_stack) << "\"}}\n";
    }
  }
  out << "]}\n";
  return out.str();
}

#if !defined(CRIMSON_HOST_TEST_STANDALONE)
namespace {

constexpr size_t kRingCapacity = 256;
constexpr size_t kMaxTopThreads = 8;

int64_t SteadyNowNs() {
  return std::chrono::duration_cast<std::chrono::nanoseconds>(
             std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

class FrameProfilerState {
 public:
  void Install() {
    if (installed_.exchange(true, std::memory_order_acq_rel)) return;
    start_ns_ = SteadyNowNs();
    InstallCpuProfiler();
  }

  void Uninstall() {
    if (!installed_.exchange(false, std::memory_order_acq_rel)) return;
    UninstallCpuProfiler();
    rex::perf::SetAllThreadCpuTracking(false);
    {
      std::lock_guard<std::mutex> lk(dump_thread_mutex_);
      dump_stop_ = true;
      pending_dump_.reset();
    }
    dump_cv_.notify_one();
    if (dump_thread_.joinable()) dump_thread_.join();
  }

  void RecordNative(const NativeRecordSample& s) {
    std::lock_guard<std::mutex> lk(native_mutex_);
    latest_native_ = s;
    has_native_ = true;
    pending_native_.push_back(s);
    if (pending_native_.size() > 16u) pending_native_.pop_front();
  }

  void RecordFrame(uint64_t frame_seq, float capture_guest_ms, bool native_active) {
    const int64_t now_ns = SteadyNowNs();
    const bool trace_on = REXCVAR_GET(crimson_perf_trace);
    const bool cpu_prof_on = IsCpuProfilerEnabled();
    const bool overlay_on = (now_ns <= overlay_active_until_ns_.load(std::memory_order_relaxed));
    rex::perf::SetAllThreadCpuTracking(trace_on || overlay_on || cpu_prof_on);

    float frame_ms = 0.0f;
    if (last_frame_ns_ > 0) {
      frame_ms = float(double(now_ns - last_frame_ns_) / 1e6);
    }
    last_frame_ns_ = now_ns;
    if (frame_ms <= 0.0f || frame_ms > 5000.0f) {
      const int64_t ft_us = rex::perf::GetSnapshotCounter(rex::perf::CounterId::kFrameTimeUs);
      if (ft_us > 0) frame_ms = float(double(ft_us) * 0.001);
    }

    ProfilerFrameSnapshot rec{};
    rec.frame_seq = frame_seq;
    rec.timestamp_us = (now_ns - start_ns_) / 1000;
    rec.frame_ms = frame_ms;
    rec.native_active = native_active;
    rec.capture_guest_ms = capture_guest_ms;

    auto snap_ms = [](rex::perf::CounterId id) -> float {
      const int64_t ns = rex::perf::GetSnapshotCounter(id);
      return (ns > 0) ? float(double(ns) / 1e6) : 0.0f;
    };
    auto delta_total_ms = [&](rex::perf::CounterId id, int64_t& prev) -> float {
      const int64_t cur = rex::perf::GetTotalCounter(id);
      const int64_t d = (has_delta_baseline_ && cur >= prev) ? (cur - prev) : 0;
      prev = cur;
      return float(double(d) / 1e6);
    };
    rec.present_ms = snap_ms(rex::perf::CounterId::kPresentDeltaNs);
    rec.xenos_decode_cpu_ms = snap_ms(rex::perf::CounterId::kGpuDecoderCpuNs);
    rec.xenos_record_busy_ms = snap_ms(rex::perf::CounterId::kGpuRecorderBusyNs);
    rec.xenos_submit_busy_ms = snap_ms(rex::perf::CounterId::kGpuSubmissionBusyNs);
    rec.gpu_fence_wait_ms =
        delta_total_ms(rex::perf::CounterId::kGpuThreadFenceWaitNs, prev_gpu_fence_wait_ns_);
    rec.title_fence_wait_ms = snap_ms(rex::perf::CounterId::kTitleGpuFenceWaitNs);
    rec.crit_region_ms = snap_ms(rex::perf::CounterId::kCriticalRegionBlockedNs);
    rec.file_io_ms = delta_total_ms(rex::perf::CounterId::kFileReadNs, prev_file_read_ns_) +
                     delta_total_ms(rex::perf::CounterId::kFileOpenNs, prev_file_open_ns_);
    rec.lzx_ms = delta_total_ms(rex::perf::CounterId::kTitleLzxNs, prev_lzx_ns_);
    has_delta_baseline_ = true;

    rec.draw_calls = rex::perf::GetSnapshotCounter(rex::perf::CounterId::kDrawCalls);
    rec.decoded_draws = rex::perf::GetSnapshotCounter(rex::perf::CounterId::kGpuDecodedDraws);
    rec.renderings = rex::perf::GetSnapshotCounter(rex::perf::CounterId::kGpuRenderings);
    rec.xma_stalls = rex::perf::GetSnapshotCounter(rex::perf::CounterId::kXmaNoSpaceStalls) +
                     rex::perf::GetSnapshotCounter(rex::perf::CounterId::kXmaNoProgressStalls);

    const uint64_t gpu_samples =
        rex::perf::GetSnapshotCounter(rex::perf::CounterId::kGuestFrameGpuTimingSamples);
    const float gpu_div = (gpu_samples > 1u) ? float(gpu_samples) : 1.0f;
    rec.total_gpu_ms = snap_ms(rex::perf::CounterId::kGuestFrameGpuTimeNs) / gpu_div;
    const float bracket_native_gpu =
        snap_ms(rex::perf::CounterId::kNativeSceneGpuTimeNs) / gpu_div;
    rec.present_gpu_ms = snap_ms(rex::perf::CounterId::kNativePresentGpuTimeNs) / gpu_div;

    NativeRecordSample nat{};
    bool have_nat = false;
    {
      std::lock_guard<std::mutex> lk(native_mutex_);
      if (!pending_native_.empty()) {
        nat = pending_native_.front();
        pending_native_.pop_front();
        while (!pending_native_.empty() && pending_native_.front().frame_seq <= frame_seq) {
          const auto& next = pending_native_.front();
          if (next.total_native_cpu_ms + next.livery_sync_ms + next.mutex_wait_ms >=
              nat.total_native_cpu_ms + nat.livery_sync_ms + nat.mutex_wait_ms) {
            nat = next;
          }
          pending_native_.pop_front();
        }
        have_nat = true;
      } else if (has_native_) {
        nat = latest_native_;
        have_nat = true;
      }
    }
    if (have_nat && native_active) {
      rec.mutex_wait_ms = nat.mutex_wait_ms;
      rec.livery_sync_ms = nat.livery_sync_ms;
      rec.tod_lut_ms = nat.tod_lut_ms;
      rec.stream_poll_ms = nat.stream_poll_ms;
      rec.car_drain_ms = nat.car_drain_ms;
      rec.world_life_ms = nat.world_life_ms;
      rec.hud_build_ms = nat.hud_build_ms;
      rec.vk_record_ms = nat.vk_record_ms;
      rec.native_cpu_total_ms = nat.total_native_cpu_ms + nat.livery_sync_ms + nat.mutex_wait_ms;
      rec.native_scene_gpu_ms = (nat.native_gpu_ms > 0.0f) ? nat.native_gpu_ms : bracket_native_gpu;
      rec.gpu_pass_count = std::min<uint32_t>(nat.gpu_pass_count, 16u);
      for (uint32_t i = 0; i < rec.gpu_pass_count; ++i) {
        rec.gpu_passes[i] = nat.gpu_passes[i];
      }
    } else if (bracket_native_gpu > 0.0f) {
      rec.native_scene_gpu_ms = bracket_native_gpu;
    }
    if (rec.total_gpu_ms <= 0.0f && rec.native_scene_gpu_ms > 0.0f) {
      rec.total_gpu_ms = rec.native_scene_gpu_ms;
    }
    if (rec.native_active && rec.gpu_fence_wait_ms > 0.0f && rec.native_cpu_total_ms > 4.0f &&
        rec.native_cpu_total_ms >= rec.gpu_fence_wait_ms * 0.5f) {
      rec.native_record_stall_ms = rec.gpu_fence_wait_ms;
    } else {
      rec.gpu_wait_only_ms = rec.gpu_fence_wait_ms;
    }
    const float nat_ref = (bracket_native_gpu > 0.0f) ? bracket_native_gpu : rec.native_scene_gpu_ms;
    rec.xenos_hud_gpu_ms = std::max(0.0f, rec.total_gpu_ms - nat_ref - rec.present_gpu_ms);

    if (trace_on || overlay_on || cpu_prof_on) {
      rex::perf::NamedThreadCpuSample raw[64]{};
      const size_t n = rex::perf::GetNamedThreadCpuSnapshot(raw, 64);
      std::array<ProfilerThreadSample, 64> sorted{};
      size_t sorted_n = 0u;
      for (size_t i = 0; i < n; ++i) {
        if (raw[i].frame_cpu_ns <= 0) continue;
        ProfilerThreadSample& ts = sorted[sorted_n++];
        std::memcpy(ts.name, raw[i].name, sizeof(ts.name));
        ts.tid = raw[i].tid;
        ts.cpu_ms = float(double(raw[i].frame_cpu_ns) / 1e6);
      }
      const size_t keep = std::min(sorted_n, kMaxTopThreads);
      if (keep > 0u) {
        std::partial_sort(
            sorted.begin(), sorted.begin() + ptrdiff_t(keep), sorted.begin() + ptrdiff_t(sorted_n),
            [](const ProfilerThreadSample& a, const ProfilerThreadSample& b) {
              return a.cpu_ms > b.cpu_ms;
            });
      }
      rec.thread_count = uint32_t(keep);
      for (uint32_t i = 0; i < rec.thread_count; ++i) rec.threads[i] = sorted[i];
    }

    if (cpu_prof_on) {
      CpuProfileFrame cpf{};
      cpf.frame_seq = rec.frame_seq;
      cpf.timestamp_us = rec.timestamp_us;
      cpf.native_active = rec.native_active;
      cpf.total_frame_ms = rec.frame_ms;
      cpf.present_ms = rec.present_ms;
      cpf.streaming_io_ms = rec.file_io_ms + rec.lzx_ms;
      cpf.capture_guest_ms = rec.capture_guest_ms;
      cpf.mutex_wait_ms = rec.mutex_wait_ms;
      cpf.livery_sync_ms = rec.livery_sync_ms;
      cpf.tod_lut_ms = rec.tod_lut_ms;
      cpf.stream_poll_ms = rec.stream_poll_ms;
      cpf.car_drain_ms = rec.car_drain_ms;
      cpf.world_life_ms = rec.world_life_ms;
      cpf.hud_build_ms = rec.hud_build_ms;
      cpf.vk_record_ms = rec.vk_record_ms;
      cpf.total_native_cpu_ms = rec.native_cpu_total_ms;
      cpf.draw_count = uint32_t(std::max<int64_t>(0, rec.draw_calls));
      if (rec.thread_count > 0u) {
        std::memcpy(cpf.top_thread_name, rec.threads[0].name, sizeof(cpf.top_thread_name));
        cpf.top_thread_ms = rec.threads[0].cpu_ms;
      }
      RecordCpuProfilerFrame(cpf);
    }

    const double threshold_ms = REXCVAR_GET(crimson_hitch_threshold_ms);
    const bool is_hitch = (frames_seen_ > 120u) && (double(rec.frame_ms) >= threshold_ms);
    std::string top_pass_name;
    float top_pass_ms = 0.0f;
    for (uint32_t i = 0; i < rec.gpu_pass_count; ++i) {
      if (rec.gpu_passes[i].gpu_ms > top_pass_ms) {
        top_pass_ms = rec.gpu_passes[i].gpu_ms;
        top_pass_name = rec.gpu_passes[i].name;
      }
    }
    if (is_hitch) {
      rec.is_hitch = true;
      const std::string culprit = ClassifyHitchCulprit(rec, threshold_ms, top_pass_name);
      std::snprintf(rec.culprit, sizeof(rec.culprit), "%s", culprit.c_str());
      const std::string hstack = crimson::hitch::LastHitchSummary();
      if (!hstack.empty()) {
        std::snprintf(rec.hitch_stack, sizeof(rec.hitch_stack), "%s", hstack.c_str());
      }
    }

    bool trigger_auto_dump = false;
    {
      std::lock_guard<std::mutex> lk(ring_mutex_);
      ring_[ring_head_ % kRingCapacity] = rec;
      ++ring_head_;
      ++frames_seen_;
      if (is_hitch) {
        if (rec.native_active) ++hitch_count_;
        else ++boot_loading_hitch_count_;
        ProfilerHitchEntry entry{};
        entry.frame_seq = frame_seq;
        entry.recorded_ns = now_ns;
        entry.frame_ms = rec.frame_ms;
        entry.total_gpu_ms = rec.total_gpu_ms;
        entry.native_cpu_ms = rec.native_cpu_total_ms;
        std::snprintf(entry.culprit, sizeof(entry.culprit), "%s", rec.culprit);
        std::snprintf(entry.top_gpu_pass, sizeof(entry.top_gpu_pass), "%s", top_pass_name.c_str());
        if (rec.thread_count > 0u) {
          std::snprintf(entry.top_thread, sizeof(entry.top_thread), "%s", rec.threads[0].name);
        }
        std::snprintf(entry.stack_summary, sizeof(entry.stack_summary), "%s", rec.hitch_stack);
        hitch_log_.push_front(entry);
        if (hitch_log_.size() > 8u) hitch_log_.pop_back();
        if (now_ns - last_hitch_log_ns_ >= 500'000'000ll) {
          last_hitch_log_ns_ = now_ns;
          RecordEvent("perf.hitch",
                      {{"frame_seq", std::to_string(frame_seq)},
                       {"phase", rec.native_active ? "gameplay" : "boot_loading"},
                       {"frame_ms", fmt::format("{:.2f}", rec.frame_ms)},
                       {"culprit", rec.culprit},
                       {"total_gpu_ms", fmt::format("{:.2f}", rec.total_gpu_ms)},
                       {"native_gpu_ms", fmt::format("{:.2f}", rec.native_scene_gpu_ms)},
                       {"xenos_gpu_ms", fmt::format("{:.2f}", rec.xenos_hud_gpu_ms)},
                       {"top_gpu_pass", top_pass_name},
                       {"top_gpu_pass_ms", fmt::format("{:.2f}", top_pass_ms)},
                       {"native_cpu_ms", fmt::format("{:.2f}", rec.native_cpu_total_ms)},
                       {"top_thread", entry.top_thread},
                       {"stack", rec.hitch_stack}});
          if (trace_on && now_ns - last_trace_dump_ns_ >= 5'000'000'000ll) {
            last_trace_dump_ns_ = now_ns;
            trigger_auto_dump = true;
          }
        }
      }
    }
    if (trigger_auto_dump) {
      RequestDump("hitch");
    }
  }

  void RequestDump(const char* reason) {
    const std::string tag = reason ? std::string(reason) : "trace";
    const bool is_auto = (tag == "hitch");
    {
      std::lock_guard<std::mutex> dlk(dump_thread_mutex_);
      if (dump_stop_) return;
      if (is_auto && (dump_busy_ || pending_dump_.has_value())) return;
    }
    std::vector<ProfilerFrameSnapshot> snap;
    uint64_t tail_seq = 0;
    {
      std::lock_guard<std::mutex> lk(ring_mutex_);
      const size_t count = std::min<size_t>(ring_head_, kRingCapacity);
      if (count == 0u) return;
      snap.reserve(count);
      const size_t start = (ring_head_ > kRingCapacity) ? (ring_head_ - kRingCapacity) : 0u;
      for (size_t i = start; i < ring_head_; ++i) {
        snap.push_back(ring_[i % kRingCapacity]);
      }
      tail_seq = snap.back().frame_seq;
    }
    const std::filesystem::path dir = LogsDir() / "traces";
    {
      std::lock_guard<std::mutex> dlk(dump_thread_mutex_);
      if (dump_stop_) return;
      if (!dump_thread_.joinable()) {
        dump_thread_ = std::thread([this]() { DumpWorkerLoop(); });
      }
      pending_dump_ = DumpJob{dir, tag, tail_seq, std::move(snap)};
    }
    dump_cv_.notify_one();
  }

  std::string LastDumpPath() const {
    std::lock_guard<std::mutex> lk(dump_path_mutex_);
    return last_dump_path_;
  }

  void NotifyOverlayVisible(bool visible) {
    if (visible) {
      overlay_active_until_ns_.store(SteadyNowNs() + 500'000'000ll, std::memory_order_relaxed);
    } else {
      overlay_active_until_ns_.store(0, std::memory_order_relaxed);
    }
  }

  bool GetUiSnapshot(ProfilerUiSnapshot& out) {
    out = {};
    out.now_ns = SteadyNowNs();
    {
      std::lock_guard<std::mutex> lk(ring_mutex_);
      out.total_hitches = hitch_count_;
      out.boot_loading_hitches = boot_loading_hitch_count_;
      out.hitch_log_count = uint32_t(std::min<size_t>(hitch_log_.size(), 8u));
      for (uint32_t i = 0; i < out.hitch_log_count; ++i) {
        out.hitch_log[i] = hitch_log_[i];
      }
      if (ring_head_ > 0u) {
        out.has_frame = true;
        out.latest = ring_[(ring_head_ - 1u) % kRingCapacity];
        const size_t hist = std::min<size_t>(ring_head_, 120u);
        const size_t start = ring_head_ - hist;
        out.history_count = uint32_t(hist);
        for (size_t i = 0; i < hist; ++i) {
          out.frame_ms_history[i] = ring_[(start + i) % kRingCapacity].frame_ms;
        }
      }
    }
    out.last_dump_path = LastDumpPath();
    return out.has_frame;
  }

 private:
  void WritePerfettoJson(const std::filesystem::path& dir, const std::string& tag,
                         uint64_t tail_seq, const std::vector<ProfilerFrameSnapshot>& frames) {
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    const auto now_s = std::chrono::duration_cast<std::chrono::seconds>(
                           std::chrono::system_clock::now().time_since_epoch())
                           .count();
    const std::filesystem::path out_path =
        dir / fmt::format("{}_{}_f{}.json", tag, now_s, tail_seq);
    const std::string json = FormatPerfettoTraceJson(frames);
    std::ofstream out(out_path, std::ios::binary | std::ios::trunc);
    if (!out) {
      REXLOG_WARN("FrameProfiler: failed to open trace output {}", out_path.string());
      return;
    }
    out.write(json.data(), std::streamsize(json.size()));
    out.close();
    {
      std::lock_guard<std::mutex> plk(dump_path_mutex_);
      last_dump_path_ = out_path.string();
    }
    REXLOG_INFO("FrameProfiler: wrote Perfetto trace ({} frames) -> {}", frames.size(),
                out_path.string());
    RecordEvent("perf.trace_dumped",
                {{"path", out_path.string()},
                 {"reason", tag},
                 {"frames", std::to_string(frames.size())}});
  }

  std::atomic<bool> installed_{false};
  std::atomic<int64_t> overlay_active_until_ns_{0};
  int64_t start_ns_ = 0;
  int64_t last_frame_ns_ = 0;
  uint64_t frames_seen_ = 0;
  bool has_delta_baseline_ = false;
  int64_t prev_gpu_fence_wait_ns_ = 0;
  int64_t prev_file_read_ns_ = 0;
  int64_t prev_file_open_ns_ = 0;
  int64_t prev_lzx_ns_ = 0;

  std::mutex native_mutex_;
  NativeRecordSample latest_native_{};
  std::deque<NativeRecordSample> pending_native_;
  bool has_native_ = false;

  std::mutex ring_mutex_;
  std::array<ProfilerFrameSnapshot, kRingCapacity> ring_{};
  size_t ring_head_ = 0;
  uint64_t hitch_count_ = 0;
  uint64_t boot_loading_hitch_count_ = 0;
  int64_t last_hitch_log_ns_ = 0;
  int64_t last_trace_dump_ns_ = 0;
  std::deque<ProfilerHitchEntry> hitch_log_;

  struct DumpJob {
    std::filesystem::path dir;
    std::string tag;
    uint64_t tail_seq = 0;
    std::vector<ProfilerFrameSnapshot> snap;
  };

  void DumpWorkerLoop() {
    std::unique_lock<std::mutex> lk(dump_thread_mutex_);
    for (;;) {
      dump_cv_.wait(lk, [this]() { return dump_stop_ || pending_dump_.has_value(); });
      if (dump_stop_) return;
      DumpJob job = std::move(*pending_dump_);
      pending_dump_.reset();
      dump_busy_ = true;
      lk.unlock();
      WritePerfettoJson(job.dir, job.tag, job.tail_seq, job.snap);
      lk.lock();
      dump_busy_ = false;
    }
  }

  std::mutex dump_thread_mutex_;
  std::condition_variable dump_cv_;
  std::thread dump_thread_;
  std::optional<DumpJob> pending_dump_;
  bool dump_busy_ = false;
  bool dump_stop_ = false;
  mutable std::mutex dump_path_mutex_;
  std::string last_dump_path_;
};

FrameProfilerState& Profiler() {
  static FrameProfilerState state;
  return state;
}

}  // namespace

void InstallFrameProfiler() { Profiler().Install(); }
void UninstallFrameProfiler() { Profiler().Uninstall(); }
void RecordProfilerFrame(uint64_t frame_seq, float capture_guest_ms, bool native_active) {
  Profiler().RecordFrame(frame_seq, capture_guest_ms, native_active);
}
void RecordNativeRenderSample(const NativeRecordSample& sample) {
  Profiler().RecordNative(sample);
}
void RequestManualTraceDump(const char* reason) { Profiler().RequestDump(reason); }
std::string LastTraceDumpPath() { return Profiler().LastDumpPath(); }
bool GetProfilerUiSnapshot(ProfilerUiSnapshot& out) { return Profiler().GetUiSnapshot(out); }
void NotifyProfilerOverlayVisible(bool visible) { Profiler().NotifyOverlayVisible(visible); }
#endif

}  // namespace crimson::diagnostics
