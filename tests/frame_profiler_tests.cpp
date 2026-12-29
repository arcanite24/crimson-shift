// Crimson Shift Wave P1: Frame Profiler, Hitch Classification & Perfetto Trace JSON tests
// (includes mandatory negative control: injected hitch > threshold triggers culprit & event).

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "diagnostics/frame_profiler.h"

#define CHECK(cond)                                                                      \
  do {                                                                                   \
    if (!(cond)) {                                                                       \
      std::fprintf(stderr, "CHECK FAILED (%s:%d): %s\n", __FILE__, __LINE__, #cond);     \
      std::exit(1);                                                                      \
    }                                                                                    \
  } while (0)

using namespace crimson::diagnostics;

int main() {
  // 1. Verify culprit classification across native/GPU/IO/sync/thread categories.
  {
    ProfilerFrameSnapshot f{};
    f.frame_ms = 42.0f;
    f.mutex_wait_ms = 9.5f;
    CHECK(ClassifyHitchCulprit(f, 25.0, "World") == "native_mutex_wait");

    f = {};
    f.frame_ms = 35.0f;
    f.livery_sync_ms = 7.2f;
    CHECK(ClassifyHitchCulprit(f, 25.0, "World") == "native_livery_sync");

    f = {};
    f.frame_ms = 38.0f;
    f.file_io_ms = 4.0f;
    f.lzx_ms = 3.5f;
    CHECK(ClassifyHitchCulprit(f, 25.0, "World") == "file_io_lzx");

    f = {};
    f.frame_ms = 32.0f;
    f.total_gpu_ms = 24.0f;
    f.native_scene_gpu_ms = 21.0f;
    f.xenos_hud_gpu_ms = 1.0f;
    CHECK(ClassifyHitchCulprit(f, 25.0, "ShadowMap") == "native_gpu:ShadowMap");
  }

  // 2. Negative control: inject a synthetic hitch > threshold and confirm both culprit
  //    classification and Perfetto instant event ("HITCH: ...") appear in trace JSON.
  {
    std::vector<ProfilerFrameSnapshot> frames;
    ProfilerFrameSnapshot ok{};
    ok.frame_seq = 100u;
    ok.timestamp_us = 1000000;
    ok.frame_ms = 4.2f;
    ok.native_active = true;
    ok.total_gpu_ms = 3.1f;
    ok.native_scene_gpu_ms = 3.0f;
    ok.gpu_pass_count = 2u;
    std::snprintf(ok.gpu_passes[0].name, sizeof(ok.gpu_passes[0].name), "ShadowMap");
    ok.gpu_passes[0].gpu_ms = 0.9f;
    std::snprintf(ok.gpu_passes[1].name, sizeof(ok.gpu_passes[1].name), "World");
    ok.gpu_passes[1].gpu_ms = 2.1f;
    frames.push_back(ok);

    ProfilerFrameSnapshot hitch{};
    hitch.frame_seq = 101u;
    hitch.timestamp_us = 1004200;
    hitch.frame_ms = 48.5f;
    hitch.native_active = true;
    hitch.car_drain_ms = 18.4f;
    hitch.total_gpu_ms = 3.2f;
    hitch.is_hitch = true;
    const std::string culprit = ClassifyHitchCulprit(hitch, 25.0, "World");
    CHECK(culprit == "native_car_upload");
    std::snprintf(hitch.culprit, sizeof(hitch.culprit), "%s", culprit.c_str());
    std::snprintf(hitch.hitch_stack, sizeof(hitch.hitch_stack), "sub_822A83C0 80%%");
    frames.push_back(hitch);

    const std::string json = FormatPerfettoTraceJson(frames);
    CHECK(json.find("\"displayTimeUnit\":\"ms\"") != std::string::npos);
    CHECK(json.find("\"traceEvents\":[") != std::string::npos);
    CHECK(json.find("\"ShadowMap\"") != std::string::npos);
    CHECK(json.find("\"HITCH: native_car_upload\"") != std::string::npos);
    CHECK(json.find("\"sub_822A83C0 80%\"") != std::string::npos);
    CHECK(json.rfind("]}\n") == json.size() - 3u);

    const std::string clean_json = FormatPerfettoTraceJson({ok});
    CHECK(clean_json.find("HITCH:") == std::string::npos);
  }

  std::printf("frame_profiler_tests: ALL PASSED\n");
  return 0;
}
