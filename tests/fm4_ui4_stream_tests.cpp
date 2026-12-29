// Release-safe (-DNDEBUG) structural + negative-control tests for FM4 TU4 Anark UI4
// command-stream encoding, 208-byte CTextureResource decoding, DigitalGauge pass_mode=1
// RTT routing, and Ui4StreamLatchRing lockstep synchronization.

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "native_renderer/forzatech_bridge/ui4_stream_latch.h"
#include "native_renderer/ui4_bridge/ui4_command_recorder.h"
#include "native_renderer/ui4_bridge/ui4_command_stream_abi.h"
#include "native_renderer/ui4_bridge/ui4_passive_hooks.h"
#include "native_renderer/ui4_bridge/ui4_texture_registry.h"

namespace {

int g_failures = 0;

#define CHECK(cond)                                                                              \
  do {                                                                                           \
    if (!(cond)) {                                                                               \
      std::fprintf(stderr, "FAIL [%s:%d]: %s\n", __FILE__, __LINE__, #cond);                     \
      ++g_failures;                                                                              \
    }                                                                                            \
  } while (false)

void WriteBe32(uint8_t* dst, uint32_t v) {
  dst[0] = static_cast<uint8_t>((v >> 24) & 0xFFu);
  dst[1] = static_cast<uint8_t>((v >> 16) & 0xFFu);
  dst[2] = static_cast<uint8_t>((v >> 8) & 0xFFu);
  dst[3] = static_cast<uint8_t>(v & 0xFFu);
}

void WriteBeF32(uint8_t* dst, float f) {
  uint32_t u = 0u;
  std::memcpy(&u, &f, sizeof(u));
  WriteBe32(dst, u);
}

void TestFm4TextureResourceDecodeAndNegativeControl() {
  using namespace crimson::native_renderer::ui4_bridge;
  std::vector<uint8_t> raw(208u, 0u);
  // Verified FM4 TU4 CTextureResource layout:
  // +36 state_primary=4, +40 state_secondary=4, +104 mode=1, +112 SSO path,
  // +144 w=512, +148 h=288, +168 flags=0x40 (sRGB bit 6), +192 ctexture_ptr=0x40123400
  WriteBe32(raw.data() + 36u, 4u);
  WriteBe32(raw.data() + 40u, 4u);
  WriteBe32(raw.data() + 104u, 1u);
  const char* sso = "hud/tach.xds";
  std::memcpy(raw.data() + 112u, sso, 12u);
  WriteBe32(raw.data() + 112u + 16u, 12u);
  WriteBe32(raw.data() + 112u + 20u, 15u);
  WriteBe32(raw.data() + 144u, 512u);
  WriteBe32(raw.data() + 148u, 288u);
  raw[168u] = 0x40u;
  WriteBe32(raw.data() + 192u, 0x40123400u);

  DecodedGuestTextureResource out{};
  CHECK(DecodeBigEndianTextureResource(raw.data(), raw.size(), nullptr, out));
  CHECK(out.ready == true);
  CHECK(out.resource_mode == 1u);
  CHECK(out.width == 512u);
  CHECK(out.height == 288u);
  CHECK(out.is_srgb == true);
  CHECK(out.ctexture_ptr == 0x40123400u);
  CHECK(out.path == "hud/tach.xds");

  // Negative control 1: unready state (4, 2) must report ready == false.
  WriteBe32(raw.data() + 40u, 2u);
  raw[168u] = 0x00u;
  DecodedGuestTextureResource nc{};
  CHECK(DecodeBigEndianTextureResource(raw.data(), raw.size(), nullptr, nc));
  CHECK(nc.ready == false);
  CHECK(nc.is_srgb == false);

  // Negative control 2: truncated buffer (<200 B) must fail cleanly.
  CHECK(!DecodeBigEndianTextureResource(raw.data(), 172u, nullptr, nc));
}

void TestTextureRegistryZeroSilentFallback() {
  using namespace crimson::native_renderer::ui4_bridge;
  Ui4TextureRegistry reg;
  reg.RegisterXds(0x41000000ull, "media/ui/icons/btn_a.xds", true, 64u, 64u);

  RegisteredUi4Texture hit{};
  CHECK(reg.Resolve(0x41000000ull, hit));
  CHECK(hit.kind == SHIFT_UI4_TEX_XDS_VFS);
  CHECK(hit.is_srgb == true);
  CHECK(hit.vfs_path == "media/ui/icons/btn_a.xds");
  CHECK(reg.unresolved_count() == 0u);

  // Negative control: unknown nonzero handle MUST fail loudly & increment unresolved_count.
  RegisteredUi4Texture miss{};
  CHECK(!reg.Resolve(0xDEADBEEFull, miss));
  CHECK(reg.unresolved_count() == 1u);
}

void TestUi4StreamMainAndDigitalGaugePasses() {
  using namespace crimson::native_renderer::ui4_bridge;
  Ui4TextureRegistry reg;
  reg.RegisterXds(0x42000000ull, "media/ui/hud/needle.xds", true, 128u, 128u);

  Ui4CommandRecorder rec(&reg);
  rec.ResetFrame(10u, 1280u, 720u);

  // 1) Main UI4 pass (pass_mode = 0) with in-pass Reverse-Z ClearDepth
  rec.BeginRender(false, 0u, 0x00000000u);
  rec.SetTexture(false, 0u, 0x42000000ull, true);
  std::vector<uint8_t> vb(3u * 32u, 0u);  // 3 vertices, stride 32
  rec.DrawPrimitive(false, 4u, 0u, 1u, 3u, vb.data(), vb.size());
  rec.ClearDepth(false, 0.0f, true, 0u);
  rec.DrawPrimitive(false, 4u, 0u, 1u, 3u, vb.data(), vb.size());
  rec.EndRender(false);

  // 2) DigitalGauge RTT pass (pass_mode = 1 -> 512x288 offscreen RTT)
  rec.BeginRender(false, 1u, 0xFF000000u);
  rec.DrawPrimitive(false, 4u, 0u, 1u, 3u, vb.data(), vb.size());
  rec.EndRender(false);

  const auto stream = rec.BuildCommandStream(1u);
  CHECK(stream.abi_version == SHIFT_UI4_STREAM_ABI_VERSION);
  CHECK(stream.command_count >= 6u);
  CHECK(stream.command_bytes != nullptr);
  CHECK(stream.command_bytes_size > 0u);

  std::vector<ShiftUi4CmdOpcode> ops;
  CHECK(Ui4CommandRecorder::ParseBinaryStreamOpcodes(stream, ops));
  CHECK(ops.size() == stream.command_count);

  // Verify FM4 BeginPass wire flags (gamma2_encode=1, fm3_pixel_snap=1, pass_mode 0 vs 1).
  size_t off = 0u;
  int main_passes = 0;
  int gauge_passes = 0;
  int clear_depths = 0;
  while (off + sizeof(ShiftUi4CmdHeader) <= stream.command_bytes_size) {
    ShiftUi4CmdHeader hdr{};
    std::memcpy(&hdr, stream.command_bytes + off, sizeof(hdr));
    CHECK(hdr.total_bytes >= sizeof(hdr));
    if (hdr.opcode == static_cast<uint32_t>(SHIFT_UI4_CMD_CLEAR_DEPTH)) {
      ShiftUi4CmdClearDepth cd{};
      std::memcpy(&cd, stream.command_bytes + off, sizeof(cd));
      CHECK(std::fabs(cd.depth_value - 0.0f) < 1e-6f);
      CHECK(cd.clear_stencil == 1u);
      ++clear_depths;
    } else if (hdr.opcode == static_cast<uint32_t>(SHIFT_UI4_CMD_BEGIN_PASS)) {
      ShiftUi4CmdBeginPass bp{};
      std::memcpy(&bp, stream.command_bytes + off, sizeof(bp));
      CHECK(bp.gamma2_encode == 1u);
      CHECK(bp.fm3_pixel_snap == 1u);
      if (bp.pass_mode == 0u) {
        ++main_passes;
        CHECK(bp.rt_target_id == 0u);
      } else if (bp.pass_mode == 1u) {
        ++gauge_passes;
        CHECK(bp.rt_target_id == 0xD1617A16u);
        CHECK(bp.rt_width == 512u);
        CHECK(bp.rt_height == 288u);
      }
    }
    off += hdr.total_bytes;
  }
  CHECK(main_passes == 1);
  CHECK(gauge_passes == 1);
  CHECK(clear_depths == 1);

  // Negative control: draw with empty VB bytes must be omitted (0 invalid records).
  rec.ResetFrame(11u, 1280u, 720u);
  rec.BeginRender(false, 0u, 0u);
  rec.DrawPrimitive(false, 4u, 0u, 1u, 3u, nullptr, 0u);
  rec.EndRender(false);
  const auto nc_stream = rec.BuildCommandStream(0u);
  std::vector<ShiftUi4CmdOpcode> nc_ops;
  CHECK(Ui4CommandRecorder::ParseBinaryStreamOpcodes(nc_stream, nc_ops));
  for (auto op : nc_ops) {
    CHECK(op != SHIFT_UI4_CMD_DRAW_FF_MESH);
  }
}

void TestUi4StreamLatchLockstepAndNegativeControl() {
  using crimson::native_renderer::forzatech_bridge::Ui4StreamLatchRing;
  Ui4StreamLatchRing<ShiftUi4FixedFuncCommandStream> latch;

  const uint8_t payload_a[16] = {1, 2, 3, 4};
  const uint8_t payload_b[16] = {5, 6, 7, 8};

  ShiftUi4FixedFuncCommandStream s10{};
  s10.abi_version = SHIFT_UI4_STREAM_ABI_VERSION;
  s10.frame_index = 10u;
  s10.command_count = 1u;
  s10.command_bytes = payload_a;
  s10.command_bytes_size = sizeof(payload_a);
  latch.Publish(s10);

  ShiftUi4FixedFuncCommandStream s12{};
  s12.abi_version = SHIFT_UI4_STREAM_ABI_VERSION;
  s12.frame_index = 12u;
  s12.command_count = 1u;
  s12.command_bytes = payload_b;
  s12.command_bytes_size = sizeof(payload_b);
  latch.Publish(s12);

  // Exact match (dt == 0) in lockstep mode
  ShiftUi4FixedFuncCommandStream out{};
  std::vector<uint8_t> bytes;
  CHECK(latch.SelectForFrame(10u, /*lockstep_exact=*/true, out, bytes));
  CHECK(out.frame_index == 10u);
  CHECK(bytes.size() == 16u && bytes[0] == 1u);

  // Negative control: lockstep must REJECT future frames (requesting frame 9 when only 10,12 exist).
  CHECK(!latch.SelectForFrame(9u, /*lockstep_exact=*/true, out, bytes));
  CHECK(latch.Stats().future_rejected == 1u);
}

void TestLightAndMat44Decoders() {
  using namespace crimson::native_renderer::ui4_bridge;
  uint8_t mat_be[64]{};
  for (int i = 0; i < 16; ++i) WriteBeF32(mat_be + i * 4, static_cast<float>(i + 1));
  float mat[16]{};
  CHECK(DecodeBigEndianMat44(mat_be, sizeof(mat_be), mat));
  CHECK(std::fabs(mat[0] - 1.0f) < 1e-5f);
  CHECK(std::fabs(mat[15] - 16.0f) < 1e-5f);

  uint8_t light_be[104]{};
  WriteBe32(light_be + 0u, 3u);  // directional
  WriteBeF32(light_be + 4u, 0.8f);
  WriteBeF32(light_be + 64u, -1.0f);
  DecodedGuestLight9 light{};
  CHECK(DecodeBigEndianLight9(light_be, sizeof(light_be), light));
  CHECK(light.light_type == 3u);
  CHECK(std::fabs(light.diffuse[0] - 0.8f) < 1e-5f);
  CHECK(std::fabs(light.dir[0] - (-1.0f)) < 1e-5f);
}

}  // namespace

int main() {
  TestFm4TextureResourceDecodeAndNegativeControl();
  TestTextureRegistryZeroSilentFallback();
  TestUi4StreamMainAndDigitalGaugePasses();
  TestUi4StreamLatchLockstepAndNegativeControl();
  TestLightAndMat44Decoders();
  if (g_failures > 0) {
    std::fprintf(stderr, "fm4_ui4_stream_tests: %d failure(s)\n", g_failures);
    return 1;
  }
  std::printf("fm4_ui4_stream_tests: ALL PASS\n");
  return 0;
}
