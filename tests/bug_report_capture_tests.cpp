// Crimson Shift Wave P1: Bug Report Capture, PNG Writer, 10s PCM WAV Ring & Session Recorder tests
// (includes mandatory negative control: injected missing-event appears in F12 missing_ledger.jsonl).

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "diagnostics/pcm_ring_buffer.h"
#include "diagnostics/session_recorder.h"
#include "ui/png_writer.h"

#define CHECK(cond)                                                                      \
  do {                                                                                   \
    if (!(cond)) {                                                                       \
      std::fprintf(stderr, "CHECK FAILED (%s:%d): %s\n", __FILE__, __LINE__, #cond);     \
      std::exit(1);                                                                      \
    }                                                                                    \
  } while (0)

using namespace crimson::diagnostics;
using namespace crimson::ui;

int main() {
  const auto tmp = std::filesystem::temp_directory_path() / "crimson_bug_capture_test";
  std::error_code ec;
  std::filesystem::remove_all(tmp, ec);
  std::filesystem::create_directories(tmp, ec);

  // 1. Verify PNG writer emits valid PNG signature + IHDR + IDAT + IEND.
  {
    std::vector<uint8_t> rgba(16u * 8u * 4u, 0u);
    for (uint32_t y = 0u; y < 8u; ++y) {
      for (uint32_t x = 0u; x < 16u; ++x) {
        const size_t i = (size_t(y) * 16u + x) * 4u;
        rgba[i + 0] = uint8_t(x * 16u);
        rgba[i + 1] = uint8_t(y * 32u);
        rgba[i + 2] = 200u;
        rgba[i + 3] = 255u;
      }
    }
    const auto png = EncodePng(rgba.data(), 16u, 8u, 16u * 4u, 4u);
    CHECK(png.size() > 40u);
    static constexpr uint8_t kPngSig[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
    CHECK(std::memcmp(png.data(), kPngSig, 8) == 0);
    CHECK(png[19] == 16u && png[23] == 8u);
    CHECK(std::memcmp(png.data() + png.size() - 8u, "IEND", 4) == 0);
  }

  // 2. Verify LockFreePcmRing chronological wrap + valid 48 kHz 16-bit stereo RIFF/WAVE output.
  {
    LockFreePcmRing ring(1024u, 48000u);
    std::vector<float> tone(1500u * 2u, 0.0f);
    for (uint32_t i = 0u; i < 1500u; ++i) {
      const float s = 0.4f * std::sin(2.0f * 3.14159265f * 440.0f * float(i) / 48000.0f);
      tone[i * 2u] = s;
      tone[i * 2u + 1u] = -s;
    }
    ring.PushInterleaved(tone.data(), 1500u);
    std::vector<float> out(1024u * 2u, 0.0f);
    uint32_t sr = 0u;
    const uint32_t got = ring.CopyRecent(out.data(), 1024u, &sr);
    CHECK(got == 1024u && sr == 48000u);
    CHECK(std::fabs(out[1023u * 2u] - tone[1499u * 2u]) < 1e-6f);

    const auto wav_path = tmp / "audio_last10s_native.wav";
    CHECK(WriteWav16Stereo(wav_path, out.data(), got, sr));
    const auto sz = std::filesystem::file_size(wav_path);
    CHECK(sz == 44u + got * 4u);
    std::ifstream wf(wav_path, std::ios::binary);
    char hdr[12]{};
    wf.read(hdr, 12);
    CHECK(std::memcmp(hdr, "RIFF", 4) == 0 && std::memcmp(hdr + 8, "WAVE", 4) == 0);
  }

  // 3. Negative control: inject a synthetic missing-asset event & verify it appears in
  //    the F12 bundle's missing_ledger.jsonl alongside bookmark.json!
  {
    SessionMissingEvent ev{};
    ev.category = 3u;
    ev.count = 7u;
    ev.first_frame = 420u;
    ev.last_frame = 426u;
    ev.car_id = 1234;
    ev.world_pos[0] = 12.5f;
    ev.world_pos[1] = 2.0f;
    ev.world_pos[2] = -44.0f;
    std::snprintf(ev.key, sizeof(ev.key), "alps_missing_curb_mat");
    std::snprintf(ev.detail, sizeof(ev.detail), "injected_negative_control_defect");

    const auto ledger = tmp / "missing_ledger.jsonl";
    const size_t n = WriteMissingEventsSnapshot(ledger, {ev});
    CHECK(n == 1u);
    std::ifstream lf(ledger);
    std::string line;
    CHECK(bool(std::getline(lf, line)));
    CHECK(line.find("\"key\":\"alps_missing_curb_mat\"") != std::string::npos);
    CHECK(line.find("\"detail\":\"injected_negative_control_defect\"") != std::string::npos);
    CHECK(line.find("\"count\":7") != std::string::npos);

    SessionBookmarkMeta bm{};
    bm.id = "BM_001_20261229T120000Z";
    bm.frame_seq = 426u;
    bm.world = "Alps/01";
    bm.car = "FER_458Italia_10";
    bm.tags = {"visual_shader", "hud_ui4"};
    bm.note = "Stage 4 HUD check";
    CHECK(WriteBookmarkMeta(tmp, bm));
    CHECK(std::filesystem::is_regular_file(tmp / "bookmark.json"));

    const std::string mf = FormatSessionManifestJson("fm4", "Forza Motorsport 4",
                                                     "2026-12-29T12:00:00Z", 30u, 10u, true);
    CHECK(mf.find("\"game\": \"fm4\"") != std::string::npos);
    CHECK(mf.find("\"renderer_abi\": 30") != std::string::npos);
    CHECK(mf.find("\"audio_abi\": 10") != std::string::npos);
  }

  std::filesystem::remove_all(tmp, ec);
  std::printf("bug_report_capture_tests: ALL PASSED\n");
  return 0;
}
