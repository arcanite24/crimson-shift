// Crimson Shift Wave P1: CPU Profiler Core aggregation, spike tracking & report export tests
// (includes mandatory negative control: injected spike > threshold populates worst_spikes & JSON/CSV).

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>

#include "diagnostics/cpu_profiler.h"

#define CHECK(cond)                                                                      \
  do {                                                                                   \
    if (!(cond)) {                                                                       \
      std::fprintf(stderr, "CHECK FAILED (%s:%d): %s\n", __FILE__, __LINE__, #cond);     \
      std::exit(1);                                                                      \
    }                                                                                    \
  } while (0)

using namespace crimson::diagnostics;

int main() {
  CpuProfilerCore core;
  core.SetEnabled(true);

  for (uint64_t i = 1u; i <= 40u; ++i) {
    CpuProfileFrame f{};
    f.frame_seq = i;
    f.timestamp_us = int64_t(i * 5000u);
    f.native_active = true;
    f.total_frame_ms = 5.0f;
    f.sim_step_ms = 1.5f;
    f.vk_record_ms = 1.2f;
    f.total_native_cpu_ms = 2.0f;
    f.has_world_pos = true;
    f.world_pos[0] = 100.0 + double(i);
    f.world_pos[1] = 12.0;
    f.world_pos[2] = -250.0;
    const bool spiked = core.PushFrame(f, 16.6, int64_t(i * 5'000'000ll), 10u);
    CHECK(!spiked);
  }
  CHECK(core.SpikeCount() == 0u);

  // Negative control: inject a 31.4 ms spike dominated by stream_poll_ms!
  {
    CpuProfileFrame spike{};
    spike.frame_seq = 41u;
    spike.timestamp_us = 205000;
    spike.native_active = true;
    spike.total_frame_ms = 31.4f;
    spike.stream_poll_ms = 21.8f;
    spike.total_native_cpu_ms = 23.0f;
    spike.has_world_pos = true;
    spike.world_pos[0] = 512.5;
    spike.world_pos[1] = 14.0;
    spike.world_pos[2] = -88.25;
    spike.world_chunks = 24u;
    spike.loaded_cars = 12u;
    const bool spiked = core.PushFrame(spike, 16.6, 205'000'000ll, 10u);
    CHECK(spiked);
  }

  CHECK(core.SpikeCount() == 1u);
  const CpuProfilerSummary s = core.ComputeSummary(16.6, 210'000'000ll);
  CHECK(s.has_data);
  CHECK(s.window_frames == 41u);
  CHECK(s.spike_count == 1u);
  CHECK(s.worst_spike_count == 1u);
  CHECK(std::string(s.worst_spikes[0].dominant_stage) == "stream_poll_ms");
  CHECK(std::fabs(s.metrics[size_t(CpuMetricId::kTotalFrame)].peak_hold_ms - 31.4f) < 0.01f);

  const std::string json = core.SerializeReportJson(16.6, 210'000'000ll, "unit_test");
  CHECK(json.find("\"spike_count\": 1") != std::string::npos);
  CHECK(json.find("\"dominant_stage\": \"stream_poll_ms\"") != std::string::npos);
  CHECK(json.find("\"stream_poll_ms\": 21.800") != std::string::npos);

  const std::string csv = core.SerializeReportCsv();
  CHECK(csv.find("frame_seq,total_frame_ms") == 0u);
  CHECK(csv.find("41,31.400") != std::string::npos);
  CHECK(csv.find("stream_poll_ms") != std::string::npos);

  const auto tmp = std::filesystem::temp_directory_path() / "crimson_cpu_prof_test";
  std::error_code ec;
  std::filesystem::remove_all(tmp, ec);
  std::string jp, cp;
  CHECK(core.WriteReportFiles(tmp, 16.6, 210'000'000ll, "unit_test", &jp, &cp));
  CHECK(std::filesystem::is_regular_file(jp));
  CHECK(std::filesystem::is_regular_file(cp));
  std::filesystem::remove_all(tmp, ec);

  core.ResetPeaks();
  CHECK(core.SpikeCount() == 0u);

  std::printf("cpu_profiler_tests: ALL PASSED\n");
  return 0;
}
