// Guest-authoritative FM4 TU4 (4D530910) Anark Gameface 4.0.7 (UI4) passive &
// Stage 5 Zero-Xenos PPC hooks.
//
// 100% RE source-of-truth verified from retail FM4 TU4 default_tu4.bin vtables
// and generated TU4 PPC C++ (.local/generated/default/):
//   - CFixedFunctionRendererX360 (vt=0x82006834, 51 slots, single bank):
//       +32 IDirect3DDevice9*, +36 clear_color, +40 light_count,
//       +44 + i*104 D3DLIGHT9[8], +1008 world, +1072 view, +1136 proj
//       kBypassSrgbDecodeGlobalVa = 0x82DFDBCC (sub_82346910)
//   - CTextureResource (vt=0x8200384C, 208B):
//       +36/+40 state, +104 mode, +112 path std::string, +144/+148 w/h,
//       +168 flags (bit 6 = is_srgb), +192/+196 CTexture*
//   - CMesh (sub_82356F00): +0 vtx_count, +4 subset_count, +48 D3DVertexBuffer,
//       +80 subsets[] (stride 36: +0 index_count, +4 D3DIndexBuffer)
//   - CDigitalGauge (vt=0x82006664): sub_8251BB50 / sub_824D1EB8 -> pass_mode=1
//   - CWMVMovie (vt=0x82159DBC): sub_8298F8E8 Open, sub_8298FB40 RenderFrame,
//       sub_82988B10 Stop (+16 path, +60 rendered_frames, +68 Y/V/U planes)
//   - CUIMovieRenderer (vt=0x820025D8): sub_824AE8B0
//   - CUIMinimapRenderer (vt=0x820029B0): sub_8235EC80
//   - CUI4PresentationRenderer (vt=0x8202BD34): sub_824CCC48
//   - CLiveryRenderManager (vt=0x820D2304): sub_82843648 ReadbackLivery
//   - CCarThumbnailManager (vt=0x8200CC14): sub_823D32C0 RenderThumbnail

#include <algorithm>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include <rex/logging/macros.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xmemory.h>

#include "diagnostics.h"
#include "guest_native/loading_screen.h"
#include "native_renderer/forzatech_bridge/forzatech_bridge.h"
#include "native_renderer/ui4_bridge/ui4_livery_baker.h"
#include "native_renderer/ui4_bridge/ui4_passive_hooks.h"
#include "native_renderer/ui4_bridge/ui4_thumbnail_writeback.h"
#include "native_renderer/ui4_bridge/ui4_wmv_color_grade.h"

namespace crimson::guest_native::ui4_passive {
namespace {

using namespace crimson::native_renderer::ui4_bridge;
namespace ftb = crimson::native_renderer::forzatech_bridge;

// Verified FM4 TU4 CFixedFunctionRendererX360 field offsets (vt=0x82006834).
constexpr uint32_t kBypassSrgbDecodeGlobalVa = 0x82DFDBCCu;
constexpr uint32_t kFfClearColorOffset = 36u;
constexpr uint32_t kFfLightCountOffset = 40u;
constexpr uint32_t kFfLightsBaseOffset = 44u;
constexpr uint32_t kFfLightStride = 104u;
constexpr uint32_t kFfWorldOffset = 1008u;
constexpr uint32_t kFfViewOffset = 1072u;
constexpr uint32_t kFfProjOffset = 1136u;

constexpr uint32_t kMaxUi4CaptureVerts = 16384u;
constexpr uint32_t kMaxUi4CaptureIndices = 65536u;

// Render-thread tracking of active CD3D9GraphicsDevice RT0 & viewport dimensions.
// Verified TU4 layout:
//   CFixedFunctionRendererX360 + 32  -> CD3D9GraphicsDevice* (vt=0x82143604)
//   CD3D9GraphicsDevice + 152        -> CSurface* (m_RenderTargets[0], sub_822DC490)
//   CSurface + 4 = width, + 8 = height (sub_82876410 / sub_82999FA8 / sub_8243ABD8)
// DigitalGaugeTexture (race 512x288) and DigitalGaugeTextureUI (Autovista 1024x576)
// render on the render thread and are isolated into pass_mode=1 (0xD1617A16).
constexpr uint32_t kFfDevicePtrOffset = 32u;
constexpr uint32_t kD3dDevRt0SurfaceOffset = 152u;
constexpr uint32_t kCSurfaceWidthOffset = 4u;
constexpr uint32_t kCSurfaceHeightOffset = 8u;
constexpr uint32_t kTexResourceCTexPtrOffset = 192u;
constexpr uint32_t kCTexD3D9PtrOffset = 4u;

thread_local uint32_t g_tl_rt0_w = 0u;
thread_local uint32_t g_tl_rt0_h = 0u;
thread_local uint32_t g_tl_vp_w = 0u;
thread_local uint32_t g_tl_vp_h = 0u;

inline bool IsPlausibleGuestVa(uint32_t va, uint32_t size) noexcept {
  if (va < 0x00010000u || size == 0u) return false;
  return va <= 0xFFFFFFFFu - size;
}

inline const uint8_t* SafeHostPtr(uint8_t* base, uint32_t va, uint32_t size) noexcept {
  if (base == nullptr || !IsPlausibleGuestVa(va, size)) return nullptr;
  auto* ks = rex::system::kernel_state();
  auto* mem = ks ? ks->memory() : nullptr;
  if (mem == nullptr) return nullptr;
  auto* heap = mem->LookupHeap(va);
  if (heap == nullptr) return nullptr;
  uint32_t alloc_size = 0u;
  if (!heap->QuerySize(va, &alloc_size) || alloc_size < size) {
    // Allow reads inside mapped heap ranges even when va isn't the base of an allocation.
    if (va < heap->heap_base() || va + size > heap->heap_base() + heap->heap_size()) {
      return nullptr;
    }
    uint32_t protect = 0u;
    if (!heap->QueryProtect(va, &protect) || protect == 0u) return nullptr;
  }
  return base + va + rex::memory::detail::PhysicalHostOffset(va);
}

inline uint8_t LoadU8(uint8_t* base, uint32_t va) noexcept {
  const auto* p = SafeHostPtr(base, va, 1u);
  return p != nullptr ? *p : 0u;
}

inline uint32_t LoadBe32(uint8_t* base, uint32_t va) noexcept {
  const auto* p = SafeHostPtr(base, va, 4u);
  if (p == nullptr) return 0u;
  uint32_t v = 0u;
  std::memcpy(&v, p, sizeof(v));
  return std::byteswap(v);
}

inline float LoadBeF32(uint8_t* base, uint32_t va) noexcept {
  return std::bit_cast<float>(LoadBe32(base, va));
}

inline const uint8_t* SafePhysPtr(uint32_t phys_addr, uint32_t byte_count) noexcept {
  if (byte_count == 0u) return nullptr;
  const uint32_t masked = phys_addr & 0x1FFFFFFFu;
  if (masked == 0u || masked > 0x20000000u - byte_count) return nullptr;
  auto* ks = rex::system::kernel_state();
  auto* mem = ks ? ks->memory() : nullptr;
  if (mem == nullptr) return nullptr;
  return mem->TranslatePhysical<const uint8_t*>(masked);
}

inline const uint8_t* SafeGuestDataPtr(uint8_t* base, uint32_t addr,
                                       uint32_t byte_count) noexcept {
  if (addr == 0u || byte_count == 0u) return nullptr;
  return addr < 0x20000000u ? SafePhysPtr(addr, byte_count)
                            : SafeHostPtr(base, addr, byte_count);
}

inline bool ReadGuestCString(uint8_t* base, uint32_t va, std::string& out,
                             size_t max_len = 256u) {
  out.clear();
  if (va == 0u) return false;
  for (size_t i = 0; i < max_len; ++i) {
    const auto* ch = SafeHostPtr(base, va + uint32_t(i), 1u);
    if (ch == nullptr) return false;
    if (*ch == 0u) return !out.empty();
    out.push_back(static_cast<char>(*ch));
  }
  return !out.empty();
}

inline bool ReadGuestMsvcString(uint8_t* base, uint32_t str_va, std::string& out,
                                size_t max_len = 256u) {
  out.clear();
  const auto* p = SafeHostPtr(base, str_va, 24u);
  if (p == nullptr) return false;
  const uint32_t len = LoadBe32(base, str_va + 16u);
  const uint32_t cap = LoadBe32(base, str_va + 20u);
  if (len == 0u || len > max_len) return false;
  if (cap >= 16u) {
    const uint32_t heap_va = LoadBe32(base, str_va);
    const auto* hp = SafeHostPtr(base, heap_va, len);
    if (hp == nullptr) return false;
    out.assign(reinterpret_cast<const char*>(hp), len);
    return true;
  }
  out.assign(reinterpret_cast<const char*>(p), std::min<uint32_t>(len, 15u));
  return true;
}

inline bool ReadGuestMsvcWStringBe(uint8_t* base, uint32_t wstr_va, std::vector<uint16_t>& out,
                                   size_t max_units = 512u) {
  out.clear();
  const auto* p = SafeHostPtr(base, wstr_va, 24u);
  if (p == nullptr) return false;
  const uint32_t len = LoadBe32(base, wstr_va + 16u);
  const uint32_t cap = LoadBe32(base, wstr_va + 20u);
  if (len == 0u || len > max_units) return false;
  const uint32_t src_va = (cap >= 8u) ? LoadBe32(base, wstr_va) : wstr_va;
  const auto* sp = SafeHostPtr(base, src_va, len * 2u);
  if (sp == nullptr) return false;
  out.resize(len);
  std::memcpy(out.data(), sp, len * 2u);
  return true;
}

inline void UnpackU64ToTwoF32(uint64_t qword, float& hi_f32, float& lo_f32) noexcept {
  hi_f32 = std::bit_cast<float>(static_cast<uint32_t>(qword >> 32));
  lo_f32 = std::bit_cast<float>(static_cast<uint32_t>(qword & 0xFFFFFFFFu));
}

inline uint32_t PrimCountToVertexCount(uint32_t prim_type, uint32_t prim_count) noexcept {
  if (prim_count == 0u) return 0u;
  switch (prim_type) {
    case 1u: return prim_count;             // POINTLIST
    case 2u: return prim_count * 2u;        // LINELIST
    case 3u: return prim_count + 1u;        // LINESTRIP
    case 4u: return prim_count * 3u;        // TRIANGLELIST
    case 5u:                                // TRIANGLESTRIP
    case 6u: return prim_count + 2u;        // TRIANGLEFAN
    default: return prim_count * 3u;
  }
}

struct GuestBoundBuffers {
  uint32_t vb_va = 0u;
  uint32_t vb_stride = 32u;
  uint32_t ib_va = 0u;
};

std::mutex g_bound_bufs_mutex;
GuestBoundBuffers g_bound_bufs{};

inline bool DecodeGuestVbVerticesBeToLe(uint8_t* base, uint32_t d3d_vb_va, uint32_t stride,
                                        uint32_t vertex_count, std::vector<uint8_t>& out_vb) {
  out_vb.clear();
  if (d3d_vb_va == 0u || vertex_count == 0u || vertex_count > kMaxUi4CaptureVerts) return false;
  if (stride < 32u || (stride & 3u) != 0u) stride = 32u;
  const uint32_t d0 = LoadBe32(base, d3d_vb_va + 24u);
  const uint32_t d1 = LoadBe32(base, d3d_vb_va + 28u);
  const uint32_t phys = d0 & 0xFFFFFFFCu;
  const uint32_t buf_bytes = (d1 & 0x00FFFFFFu) * 4u;
  const uint32_t need_bytes = vertex_count * stride;
  if (buf_bytes != 0u && need_bytes > buf_bytes) return false;
  const auto* src = SafePhysPtr(phys, need_bytes);
  if (src == nullptr) return false;
  out_vb.resize(static_cast<size_t>(vertex_count) * 32u);
  for (uint32_t v = 0; v < vertex_count; ++v) {
    const uint8_t* sv = src + static_cast<size_t>(v) * stride;
    uint8_t* dv = out_vb.data() + static_cast<size_t>(v) * 32u;
    for (uint32_t f = 0; f < 8u; ++f) {
      uint32_t be = 0u;
      std::memcpy(&be, sv + f * 4u, 4u);
      const uint32_t le = std::byteswap(be);
      std::memcpy(dv + f * 4u, &le, 4u);
    }
  }
  return true;
}

inline bool DecodeGuestIbIndicesBeToLe(uint8_t* base, uint32_t d3d_ib_va, uint32_t index_count,
                                       std::vector<uint8_t>& out_ib, bool& out_index32,
                                       uint32_t& out_max_idx) {
  out_ib.clear();
  out_index32 = false;
  out_max_idx = 0u;
  if (d3d_ib_va == 0u || index_count == 0u || index_count > kMaxUi4CaptureIndices) return false;
  const uint32_t phys = LoadBe32(base, d3d_ib_va + 24u);
  const uint32_t buf_bytes = LoadBe32(base, d3d_ib_va + 28u);
  const bool idx32 =
      (buf_bytes >= index_count * 4u) && ((LoadBe32(base, d3d_ib_va + 20u) & 0x80000000u) != 0u);
  const uint32_t elem = idx32 ? 4u : 2u;
  const uint32_t need_bytes = index_count * elem;
  if (buf_bytes != 0u && need_bytes > buf_bytes) return false;
  const auto* src = SafePhysPtr(phys, need_bytes);
  if (src == nullptr) return false;
  out_index32 = idx32;
  out_ib.resize(need_bytes);
  if (idx32) {
    for (uint32_t i = 0; i < index_count; ++i) {
      uint32_t be = 0u;
      std::memcpy(&be, src + i * 4u, 4u);
      const uint32_t le = std::byteswap(be);
      out_max_idx = std::max(out_max_idx, le);
      std::memcpy(out_ib.data() + i * 4u, &le, 4u);
    }
  } else {
    for (uint32_t i = 0; i < index_count; ++i) {
      uint16_t be = 0u;
      std::memcpy(&be, src + i * 2u, 2u);
      const uint16_t le = std::byteswap(be);
      out_max_idx = std::max<uint32_t>(out_max_idx, le);
      std::memcpy(out_ib.data() + i * 2u, &le, 2u);
    }
  }
  return true;
}

inline bool ReadTextRenderInfoFromGuest(uint8_t* base, uint32_t info_va, RecordedTextDraw& out) {
  const auto* raw = SafeHostPtr(base, info_va, 184u);
  if (raw == nullptr) return false;
  std::string font_name;
  const bool has_font = ReadGuestMsvcString(base, info_va, font_name, 128u);
  std::vector<uint16_t> utf16be;
  const bool has_text = ReadGuestMsvcWStringBe(base, info_va + 28u, utf16be, 512u);
  return DecodeBigEndianTextRenderInfo(raw, 184u, has_font ? font_name.c_str() : nullptr,
                                       has_text ? utf16be.data() : nullptr,
                                       has_text ? utf16be.size() : 0u, out);
}

inline void RegisterGuestTextureIfNeeded(uint8_t* base, uint32_t res_va,
                                         DecodedGuestTextureResource& decoded) {
  decoded = {};
  if (res_va == 0u) return;
  const auto* raw = SafeHostPtr(base, res_va, 208u);
  if (raw == nullptr) return;
  std::string heap_path;
  ReadGuestMsvcString(base, res_va + 112u, heap_path, 256u);
  if (!DecodeBigEndianTextureResource(raw, 208u, heap_path.empty() ? nullptr : heap_path.c_str(),
                                      decoded)) {
    return;
  }
  auto& reg = Ui4PassiveBridge::Instance().textures();
  const uint64_t key = static_cast<uint64_t>(res_va);

  // Preserve guest-decoded WMV RGBA frames so SetTexture doesn't overwrite kind=7.
  if (decoded.path.find(".wmv") != std::string::npos ||
      decoded.path.find(".bik") != std::string::npos) {
    RegisteredUi4Texture existing{};
    if (reg.Resolve(key, existing) && existing.kind == SHIFT_UI4_TEX_RAW_RGBA) return;
  }

  if (decoded.resource_mode == 3u || decoded.path.find("map render") != std::string::npos ||
      decoded.path.find("DigitalGauge") != std::string::npos ||
      decoded.path.find(".wmv") != std::string::npos ||
      decoded.path.find(".bik") != std::string::npos) {
    ShiftUi4TextureKind kind = SHIFT_UI4_TEX_RTT_PRESENTATION;
    if (decoded.path.find("UIThumBig") != std::string::npos ||
        decoded.path.find("UIThumbnail") != std::string::npos) {
      kind = SHIFT_UI4_TEX_RTT_THUMBNAIL;
    } else if (decoded.path.find("LivRender") != std::string::npos ||
               decoded.path.find("Livery") != std::string::npos) {
      kind = SHIFT_UI4_TEX_RTT_LIVERY;
    } else if (decoded.path.find(".wmv") != std::string::npos ||
               decoded.path.find(".bik") != std::string::npos ||
               decoded.path.find("VOOverlay") != std::string::npos ||
               decoded.path.find("Movie") != std::string::npos) {
      kind = SHIFT_UI4_TEX_MOVIE_YUV;
    } else if (decoded.path.find("map") != std::string::npos ||
               decoded.path.find("Map") != std::string::npos) {
      kind = SHIFT_UI4_TEX_MAP_RT;
    }
    reg.RegisterRtt(key, kind, decoded.path.empty() ? "fm4_rtt" : decoded.path, decoded.is_srgb,
                    decoded.width, decoded.height);
  } else if (!decoded.path.empty()) {
    reg.RegisterXds(key, decoded.path, decoded.is_srgb, decoded.width, decoded.height);
  }
}

struct ObservedWmvState {
  std::mutex mutex;
  uint32_t cwm_va = 0u;
  uint32_t active_dst_d3dtex = 0u;
  uint32_t last_converted_frames = 0u;
  uint16_t width = 0u;
  uint16_t height = 0u;
  std::string path;
  std::vector<uint8_t> rgba;
  std::unordered_map<uint64_t, uint32_t> uploaded_frame_by_res_key;
};

ObservedWmvState& WmvState() {
  static ObservedWmvState s;
  return s;
}

void CaptureGuestWmvFrame(uint32_t self_va, uint8_t* base) {
  if (SafeHostPtr(base, self_va, 72u) == nullptr) return;
  const uint32_t rendered_frames = LoadBe32(base, self_va + 60u);
  if (rendered_frames == 0u) return;
  {
    auto& st = WmvState();
    std::lock_guard<std::mutex> lock(st.mutex);
    if (st.cwm_va == self_va && st.last_converted_frames == rendered_frames && !st.rgba.empty()) {
      return;
    }
  }
  const uint32_t planes_va = LoadBe32(base, self_va + 68u);
  if (planes_va == 0u || SafeHostPtr(base, planes_va, 48u) == nullptr) return;
  // Verified FM4 TU4 sub_8298FB40 (mulli r30, r29, 24): double-buffered 24-byte
  // slot stride (+0=Y tex, +4=V tex, +8=U tex, +12/+16/+20=plane byte sizes).
  const uint32_t slot = rendered_frames & 1u;
  const uint32_t y_tex_va = LoadBe32(base, planes_va + slot * 24u + 0u);
  const uint32_t v_tex_va = LoadBe32(base, planes_va + slot * 24u + 4u);
  const uint32_t u_tex_va = LoadBe32(base, planes_va + slot * 24u + 8u);
  if (!y_tex_va || !u_tex_va || !v_tex_va) return;

  auto read_l8_plane = [base](uint32_t tex_va, uint32_t& out_w, uint32_t& out_h,
                              uint32_t& out_pitch, const uint8_t*& out_ptr) -> bool {
    if (SafeHostPtr(base, tex_va, 52u) == nullptr) return false;
    const uint32_t f2 = LoadBe32(base, tex_va + 36u);
    const uint32_t f1 = LoadBe32(base, tex_va + 32u);
    const uint32_t f0 = LoadBe32(base, tex_va + 28u);
    out_w = (f2 & 0x1FFFu) + 1u;
    out_h = ((f2 >> 13) & 0x1FFFu) + 1u;
    out_pitch = ((f0 >> 22) & 0x1FFu) * 32u;
    if (out_pitch < out_w) out_pitch = (out_w + 255u) & ~255u;
    const uint32_t phys = f1 & 0xFFFFF000u;
    if (out_w == 0u || out_h == 0u || out_w > 1920u || out_h > 1080u) return false;
    out_ptr = SafeGuestDataPtr(base, phys, out_pitch * out_h);
    return out_ptr != nullptr;
  };

  uint32_t yw = 0u, yh = 0u, yp = 0u, uw = 0u, uh = 0u, up = 0u, vw = 0u, vh = 0u, vp = 0u;
  const uint8_t* yptr = nullptr;
  const uint8_t* uptr = nullptr;
  const uint8_t* vptr = nullptr;
  if (!read_l8_plane(y_tex_va, yw, yh, yp, yptr) || !read_l8_plane(u_tex_va, uw, uh, up, uptr) ||
      !read_l8_plane(v_tex_va, vw, vh, vp, vptr)) {
    return;
  }
  const WmvColorGradeConstants grade = DefaultBt709WmvConstants();
  std::vector<uint8_t> rgba;
  ConvertGuestYuv420ToRgba(yptr, yp, vptr, vp, uptr, up, yw, yh, grade, rgba);
  if (rgba.empty()) return;
  std::string wmv_path;
  (void)ReadGuestMsvcString(base, self_va + 16u, wmv_path, 256u);
  {
    auto& st = WmvState();
    std::lock_guard<std::mutex> lock(st.mutex);
    st.cwm_va = self_va;
    st.last_converted_frames = rendered_frames;
    st.width = static_cast<uint16_t>(yw);
    st.height = static_cast<uint16_t>(yh);
    st.path = wmv_path;
    st.rgba = std::move(rgba);
  }
}

void RecordGuestWmvRenderTarget(uint32_t cwm_va, uint32_t dst_d3dtex, uint8_t* base) {
  CaptureGuestWmvFrame(cwm_va, base);
  if (dst_d3dtex != 0u) {
    auto& st = WmvState();
    std::lock_guard<std::mutex> lock(st.mutex);
    st.cwm_va = cwm_va;
    st.active_dst_d3dtex = dst_d3dtex;
  }
}

inline void QueryActiveRenderThreadRtDims(uint8_t* base, uint32_t ff_self_va,
                                          uint32_t& out_w, uint32_t& out_h) noexcept {
  out_w = 0u;
  out_h = 0u;
  const uint32_t dev_va = LoadBe32(base, ff_self_va + kFfDevicePtrOffset);
  if (dev_va != 0u) {
    const uint32_t surf_va = LoadBe32(base, dev_va + kD3dDevRt0SurfaceOffset);
    if (surf_va != 0u) {
      out_w = LoadBe32(base, surf_va + kCSurfaceWidthOffset);
      out_h = LoadBe32(base, surf_va + kCSurfaceHeightOffset);
    }
  }
  if (out_w == 0u || out_h == 0u) {
    out_w = g_tl_rt0_w;
    out_h = g_tl_rt0_h;
  }
  if (out_w == 0u || out_h == 0u) {
    out_w = g_tl_vp_w;
    out_h = g_tl_vp_h;
  }
}

}  // namespace

void FlushUi4FrameForVdSwap(uint64_t source_frame_seq) {
  auto& bridge = Ui4PassiveBridge::Instance();
  if (!bridge.IsCaptureEnabled()) return;

  const uint8_t proj_mode = bridge.IsNativeElideEnabled() ? 1u : 0u;
  auto stream = bridge.recorder().BuildCommandStream(proj_mode);
  stream.frame_index = static_cast<uint32_t>(source_frame_seq);
  ftb::PublishUi4CommandStreamRaw(&stream);

  if (!bridge.DumpDirectory().empty()) {
    bridge.FlushFrameDump(static_cast<uint32_t>(source_frame_seq), proj_mode);
  }

  // Emit Ui4Elide telemetry matching tools/verify-zero-xenos-lifecycle.py contract:
  //   "Ui4Elide (frame=<N>): elided=<E> submitted=<S>"
  if (bridge.IsNativeElideEnabled()) {
    const uint64_t elided = bridge.xenos_ui4_draws_elided();
    const uint64_t submitted = bridge.xenos_ui4_draws_submitted();
    static std::atomic<bool> s_logged_first_nonzero{false};
    const bool first_nonzero =
        (elided > 0u) && !s_logged_first_nonzero.exchange(true, std::memory_order_relaxed);
    if (first_nonzero || source_frame_seq == 1u || (source_frame_seq % 60u) == 0u) {
      REXLOG_INFO("Ui4Elide (frame={}): elided={} submitted={}", source_frame_seq, elided,
                  submitted);
    }
  }

  bridge.recorder().ResetFrame(static_cast<uint32_t>(source_frame_seq + 1u), 1280u, 720u);
}

}  // namespace crimson::guest_native::ui4_passive

// ============================================================================
// Verified FM4 TU4 PPC Hooks (CFixedFunctionRendererX360 + UI4 + Gauges + FMV)
// ============================================================================
extern "C" {

// CFixedFunctionRendererX360 (vt=0x82006834)
REX_FUNC(__imp__sub_823A47D0);  // [1]  ClearZBuffer
REX_FUNC(__imp__sub_828B4FF8);  // [2]  SetClearColor
REX_FUNC(__imp__sub_823857E8);  // [5]  BeginRender (+948=1, +1201=1)
REX_FUNC(__imp__sub_822CEB28);  // [6]  EndRender (+1201=0)
REX_FUNC(__imp__sub_822F5948);  // [8]  SetRenderState (dev->vtable[24]; called by vt[23]/vt[24])
REX_FUNC(__imp__sub_82969268);  // [9]  SetSamplerState (dev->vtable[32])
REX_FUNC(__imp__sub_82877C38);  // [12] SetStreamSource
REX_FUNC(__imp__sub_8287C118);  // [13] SetStreamSource_Res
REX_FUNC(__imp__sub_82877C68);  // [15] SetIndices
REX_FUNC(__imp__sub_8287D8B8);  // [17] DrawIndexedPrimitive (ELIDABLE)
REX_FUNC(__imp__sub_8287D900);  // [18] DrawPrimitive (ELIDABLE)
REX_FUNC(__imp__sub_82356EC8);  // [19] DrawMesh (ELIDABLE)
REX_FUNC(__imp__sub_822B7470);  // [27] ResetLights
REX_FUNC(__imp__sub_82383A70);  // [28] AddLight
REX_FUNC(__imp__sub_82346910);  // [29] SetMaterial
REX_FUNC(__imp__sub_82342270);  // [30] SetTexture
REX_FUNC(__imp__sub_823526B8);  // [31] ClearTexture
REX_FUNC(__imp__sub_82347538);  // [32] SetTextureColorOp
REX_FUNC(__imp__sub_823476E0);  // [33] SetTextureAlphaOp
REX_FUNC(__imp__sub_8234B6B8);  // [34] SetTextureSaturation
REX_FUNC(__imp__sub_8234B638);  // [36] SetTextureTransform
REX_FUNC(__imp__sub_82876840);  // [37] ClearTextures
REX_FUNC(__imp__sub_822F9D48);  // [38] DrawText (ELIDABLE)
REX_FUNC(__imp__sub_82354BD8);  // [41] SetWorldTransform
REX_FUNC(__imp__sub_82399828);  // [42] SetViewTransform
REX_FUNC(__imp__sub_823998F8);  // [43] SetProjTransform
REX_FUNC(__imp__sub_82877C98);  // [47] SetViewport
REX_FUNC(__imp__sub_8287A640);  // [48] ResetState

// CTextureResource (vt=0x8200384C)
REX_FUNC(__imp__sub_82869820);  // Load
REX_FUNC(__imp__sub_82865E28);  // ~dtor

// CD3D9GraphicsDevice (vt=0x82143604) render-thread RT0 tracking for DigitalGauge RTT isolation
REX_FUNC(__imp__sub_822DC490);  // CD3D9GraphicsDevice::SetRenderTarget (vt[51])

// CWMVMovie (vt=0x82159DBC) & CUIMovieRenderer (vt=0x820025D8)
REX_FUNC(__imp__sub_8298F8E8);  // CWMVMovie::Open (vt[1])
REX_FUNC(__imp__sub_8298A8A0);  // CWMVMovie::Play (vt[2])
REX_FUNC(__imp__sub_82988B10);  // CWMVMovie::Stop (vt[3])
REX_FUNC(__imp__sub_823A9740);  // CWMVMovie::IsPlaying (vt[5])
REX_FUNC(__imp__sub_8298FB40);  // CWMVMovie::RenderFrame (vt[7])
REX_FUNC(__imp__sub_8298FE60);  // CWMVMovie::Update (vt[9])
REX_FUNC(__imp__sub_82992048);  // CWMVMovie::RenderToTexture (vt[21])
REX_FUNC(__imp__sub_8298FFA8);  // CWMVMovie::RenderYuvToD3DTexture
REX_FUNC(__imp__sub_824AE8B0);  // CUIMovieRenderer::Render
REX_FUNC(__imp__sub_8246E538);  // CWaitMovie::SetState (vt[4])
REX_FUNC(__imp__sub_82853370);  // Guest operator new
REX_FUNC(__imp__sub_8298AA58);  // MovieFinishedEvent::ctor
REX_FUNC(__imp__sub_82339860);  // std::string::assign(dst, src, pos, npos)
REX_FUNC(__imp__sub_822A4038);  // EventBus::Get
REX_FUNC(__imp__sub_82947780);  // EventBus::Publish (vt=0x8200227C [4])
REX_FUNC(__imp__sub_82440430);  // MovieEventHandle::ctor

// Bounded custom renderers & GPU->CPU readback retirement
REX_FUNC(__imp__sub_8235EC80);  // CUIMinimapRenderer::Render
REX_FUNC(__imp__sub_824CCC48);  // CUI4PresentationRenderer::Render
REX_FUNC(__imp__sub_82843648);  // CLiveryRenderManager::ReadbackLivery
REX_FUNC(__imp__sub_823D32C0);  // CCarThumbnailManager::RenderThumbnail

namespace {
using namespace crimson::guest_native::ui4_passive;
using namespace crimson::native_renderer::ui4_bridge;
namespace ftb = crimson::native_renderer::forzatech_bridge;
}  // namespace

REX_FUNC(sub_823857E8) {  // [5] BeginRender (+948=1, +1201=1)
  auto& b = Ui4PassiveBridge::Instance();
  if (b.IsCaptureEnabled()) {
    const uint32_t clear_argb = LoadBe32(base, ctx.r3.u32 + kFfClearColorOffset);
    uint32_t rt_w = 0u;
    uint32_t rt_h = 0u;
    QueryActiveRenderThreadRtDims(base, ctx.r3.u32, rt_w, rt_h);
    const bool rt_is_gauge = IsDigitalGaugeRtDimensions(rt_w, rt_h);
    const bool vp_is_gauge = IsDigitalGaugeRtDimensions(g_tl_vp_w, g_tl_vp_h);
    const uint32_t eff_w = rt_is_gauge ? rt_w : (vp_is_gauge ? g_tl_vp_w : rt_w);
    const uint32_t eff_h = rt_is_gauge ? rt_h : (vp_is_gauge ? g_tl_vp_h : rt_h);
    const uint32_t rt_mode = (rt_is_gauge || vp_is_gauge) ? 1u : 0u;
    if (rt_mode == 1u) {
      static std::atomic<uint32_t> s_logged_gauge_dim{0u};
      const uint32_t dim_sig = (eff_w << 16) | eff_h;
      if (s_logged_gauge_dim.exchange(dim_sig, std::memory_order_relaxed) != dim_sig) {
        REXLOG_INFO("UI4 DigitalGauge RTT isolated on render thread -> pass_mode=1 ({}x{})",
                    eff_w, eff_h);
      }
    }
    b.recorder().BeginRender(false, rt_mode, clear_argb, eff_w, eff_h);
  }
  __imp__sub_823857E8(ctx, base);
}

REX_FUNC(sub_822DC490) {  // CD3D9GraphicsDevice::SetRenderTarget (vt=0x82143604 [51])
  if (ctx.r4.u32 == 0u) {
    const uint32_t surf_va = (ctx.r5.u32 != 0u) ? LoadBe32(base, ctx.r5.u32) : 0u;
    const uint32_t rt_w = (surf_va != 0u) ? LoadBe32(base, surf_va + kCSurfaceWidthOffset) : 0u;
    const uint32_t rt_h = (surf_va != 0u) ? LoadBe32(base, surf_va + kCSurfaceHeightOffset) : 0u;
    g_tl_rt0_w = rt_w;
    g_tl_rt0_h = rt_h;
    auto& b = Ui4PassiveBridge::Instance();
    if (b.IsCaptureEnabled() && rt_w > 0u && rt_h > 0u) {
      const uint32_t rt_mode = IsDigitalGaugeRtDimensions(rt_w, rt_h) ? 1u : 0u;
      b.recorder().SyncRenderTarget(rt_mode, rt_w, rt_h);
    }
  }
  __imp__sub_822DC490(ctx, base);
}

REX_FUNC(sub_822CEB28) {  // [6] EndRender (+1201=0)
  auto& b = Ui4PassiveBridge::Instance();
  if (b.IsCaptureEnabled() && LoadU8(base, ctx.r3.u32 + 1201u) != 0u) {
    b.recorder().EndRender(false);
  }
  __imp__sub_822CEB28(ctx, base);
}

REX_FUNC(sub_823A47D0) {  // [1] ClearZBuffer (FM4 TU4 Reverse-Z clear to 0.0f; skips when *(this+948)!=0, then clears +948=0)
  auto& b = Ui4PassiveBridge::Instance();
  const uint32_t self_va = ctx.r3.u32;
  const bool has_dev = (LoadBe32(base, self_va + 32u) != 0u);
  const uint8_t skip_clear = LoadU8(base, self_va + 948u);
  if (b.IsCaptureEnabled() && has_dev && skip_clear == 0u) {
    const bool clear_stencil = ((ctx.r4.u32 & 0xFFu) != 0u);
    b.recorder().ClearDepth(false, 0.0f, clear_stencil, 0u);
  }
  if (b.IsCaptureEnabled() && b.IsNativeElideEnabled()) {
    if (has_dev) {
      if (SafeHostPtr(base, self_va + 948u, 1u) != nullptr) {
        base[self_va + 948u] = 0u;  // Match loc_823A4834: clear first-call guard so subsequent layer clears fire!
      }
    }
    return;  // Avoid Xenos EDRAM clear in Stage 5 zero-Xenos mode
  }
  __imp__sub_823A47D0(ctx, base);
}

REX_FUNC(sub_828B4FF8) {  // [2] SetClearColor
  __imp__sub_828B4FF8(ctx, base);
}

REX_FUNC(sub_822F5948) {  // [8] SetRenderState (Xbox 360 D3DRS byte-offset table)
  auto& b = Ui4PassiveBridge::Instance();
  if (b.IsCaptureEnabled()) {
    b.recorder().SetRenderState(false, ctx.r4.u32, ctx.r5.u32);
  }
  __imp__sub_822F5948(ctx, base);
}

REX_FUNC(sub_82969268) {  // [9] SetSamplerState
  auto& b = Ui4PassiveBridge::Instance();
  if (b.IsCaptureEnabled()) {
    b.recorder().SetSamplerState(false, ctx.r4.u32, ctx.r5.u32, ctx.r6.u32);
  }
  __imp__sub_82969268(ctx, base);
}

REX_FUNC(sub_82877C38) {  // SetStreamSource
  auto& b = Ui4PassiveBridge::Instance();
  if (b.IsCaptureEnabled()) {
    const uint32_t stride = ctx.r6.u32 != 0u ? ctx.r6.u32 : 32u;
    {
      std::lock_guard<std::mutex> lock(g_bound_bufs_mutex);
      g_bound_bufs.vb_va = ctx.r5.u32;
      g_bound_bufs.vb_stride = stride;
    }
    b.recorder().SetStreamSource(false, ctx.r5.u32, stride);
  }
  __imp__sub_82877C38(ctx, base);
}

REX_FUNC(sub_8287C118) {  // SetStreamSource_Res
  auto& b = Ui4PassiveBridge::Instance();
  if (b.IsCaptureEnabled()) {
    const uint32_t vb_res = LoadBe32(base, ctx.r5.u32 + 28u);
    {
      std::lock_guard<std::mutex> lock(g_bound_bufs_mutex);
      g_bound_bufs.vb_va = vb_res;
      g_bound_bufs.vb_stride = 32u;
    }
    b.recorder().SetStreamSource(false, vb_res, 32u);
  }
  __imp__sub_8287C118(ctx, base);
}

REX_FUNC(sub_82877C68) {  // SetIndices
  auto& b = Ui4PassiveBridge::Instance();
  if (b.IsCaptureEnabled()) {
    {
      std::lock_guard<std::mutex> lock(g_bound_bufs_mutex);
      g_bound_bufs.ib_va = ctx.r4.u32;
    }
    b.recorder().SetIndices(false, ctx.r4.u32);
  }
  __imp__sub_82877C68(ctx, base);
}

REX_FUNC(sub_8287D8B8) {  // DrawIndexedPrimitive (ELIDABLE)
  auto& b = Ui4PassiveBridge::Instance();
  if (b.IsCaptureEnabled()) {
    const uint32_t prim_type = ctx.r4.u32;
    const uint32_t prim_count = ctx.r5.u32;
    const uint32_t index_count = PrimCountToVertexCount(prim_type, prim_count);
    GuestBoundBuffers bb{};
    {
      std::lock_guard<std::mutex> lock(g_bound_bufs_mutex);
      bb = g_bound_bufs;
    }
    std::vector<uint8_t> vb_le;
    std::vector<uint8_t> ib_le;
    bool idx32 = false;
    uint32_t max_idx = 0u;
    uint32_t vtx_count = 0u;
    if (DecodeGuestIbIndicesBeToLe(base, bb.ib_va, index_count, ib_le, idx32, max_idx)) {
      vtx_count = max_idx + 1u;
      if (!DecodeGuestVbVerticesBeToLe(base, bb.vb_va, bb.vb_stride, vtx_count, vb_le)) {
        vtx_count = 0u;
        vb_le.clear();
      }
    }
    b.recorder().DrawIndexedPrimitive(false, prim_type, 0u, 0u, prim_count, vtx_count,
                                      vb_le.empty() ? nullptr : vb_le.data(), vb_le.size(),
                                      ib_le.empty() ? 0u : index_count,
                                      ib_le.empty() ? nullptr : ib_le.data(), ib_le.size(), idx32);
    if (b.ShouldElideXenosUi4Draw()) return;
  }
  __imp__sub_8287D8B8(ctx, base);
}

REX_FUNC(sub_8287D900) {  // DrawPrimitive (ELIDABLE)
  auto& b = Ui4PassiveBridge::Instance();
  if (b.IsCaptureEnabled()) {
    const uint32_t prim_type = ctx.r4.u32;
    const uint32_t prim_count = ctx.r5.u32;
    const uint32_t vtx_count = PrimCountToVertexCount(prim_type, prim_count);
    GuestBoundBuffers bb{};
    {
      std::lock_guard<std::mutex> lock(g_bound_bufs_mutex);
      bb = g_bound_bufs;
    }
    std::vector<uint8_t> vb_le;
    const bool ok = DecodeGuestVbVerticesBeToLe(base, bb.vb_va, bb.vb_stride, vtx_count, vb_le);
    b.recorder().DrawPrimitive(false, prim_type, 0u, prim_count, ok ? vtx_count : 0u,
                               ok ? vb_le.data() : nullptr, ok ? vb_le.size() : 0u);
    if (b.ShouldElideXenosUi4Draw()) return;
  }
  __imp__sub_8287D900(ctx, base);
}

REX_FUNC(sub_82356EC8) {  // DrawMesh (ELIDABLE)
  auto& b = Ui4PassiveBridge::Instance();
  if (b.IsCaptureEnabled()) {
    const uint32_t mesh_va = ctx.r4.u32;
    const uint32_t subset_idx = ctx.r5.u32;
    std::vector<uint8_t> vb_le;
    std::vector<uint8_t> ib_le;
    uint32_t vtx_count = 0u;
    uint32_t idx_count = 0u;
    bool idx32 = false;
    if (SafeHostPtr(base, mesh_va, 84u) != nullptr) {
      const uint32_t mesh_vtx = LoadBe32(base, mesh_va + 0u);
      const uint32_t sub_cnt = LoadBe32(base, mesh_va + 4u);
      if (DecodeGuestVbVerticesBeToLe(base, mesh_va + 48u, 32u, mesh_vtx, vb_le)) {
        vtx_count = mesh_vtx;
        if (sub_cnt > 0u && subset_idx < sub_cnt) {
          const uint32_t subs_va = LoadBe32(base, mesh_va + 80u);
          const uint32_t sub_va = subs_va + subset_idx * 36u;
          if (SafeHostPtr(base, sub_va, 36u) != nullptr) {
            const uint32_t ic = LoadBe32(base, sub_va + 0u);
            uint32_t max_idx = 0u;
            if (DecodeGuestIbIndicesBeToLe(base, sub_va + 4u, ic, ib_le, idx32, max_idx)) {
              idx_count = ic;
            }
          }
        }
      }
    }
    b.recorder().DrawMesh(false, mesh_va, subset_idx, vtx_count,
                          vb_le.empty() ? nullptr : vb_le.data(), vb_le.size(), idx_count,
                          ib_le.empty() ? nullptr : ib_le.data(), ib_le.size(), idx32);
    if (b.ShouldElideXenosUi4Draw()) return;
  }
  __imp__sub_82356EC8(ctx, base);
}

REX_FUNC(sub_822B7470) {  // ResetLights
  auto& b = Ui4PassiveBridge::Instance();
  if (b.IsCaptureEnabled()) b.recorder().ResetLights(false);
  __imp__sub_822B7470(ctx, base);
}

REX_FUNC(sub_82383A70) {  // AddLight
  const uint32_t self_va = ctx.r3.u32;
  __imp__sub_82383A70(ctx, base);
  auto& b = Ui4PassiveBridge::Instance();
  if (b.IsCaptureEnabled()) {
    const uint32_t count = LoadBe32(base, self_va + kFfLightCountOffset);
    if (count > 0u && count <= 8u) {
      const uint32_t light_va = self_va + kFfLightsBaseOffset + (count - 1u) * kFfLightStride;
      const auto* raw = SafeHostPtr(base, light_va, kFfLightStride);
      DecodedGuestLight9 light{};
      if (raw != nullptr && DecodeBigEndianLight9(raw, kFfLightStride, light)) {
        const bool bypass_srgb = LoadU8(base, kBypassSrgbDecodeGlobalVa) != 0u;
        b.recorder().AddLight(false, light.light_type, light.diffuse, light.specular, light.ambient,
                              light.pos, light.dir, light.falloff, light.atten, light.theta,
                              light.phi, bypass_srgb);
      }
    }
  }
}

REX_FUNC(sub_82346910) {  // SetMaterial
  auto& b = Ui4PassiveBridge::Instance();
  if (b.IsCaptureEnabled()) {
    float diffuse[4]{}, ambient[4]{}, specular[4]{}, emissive[4]{};
    UnpackU64ToTwoF32(ctx.r4.u64, diffuse[0], diffuse[1]);
    UnpackU64ToTwoF32(ctx.r5.u64, diffuse[2], diffuse[3]);
    UnpackU64ToTwoF32(ctx.r6.u64, ambient[0], ambient[1]);
    UnpackU64ToTwoF32(ctx.r7.u64, ambient[2], ambient[3]);
    UnpackU64ToTwoF32(ctx.r8.u64, specular[0], specular[1]);
    UnpackU64ToTwoF32(ctx.r9.u64, specular[2], specular[3]);
    UnpackU64ToTwoF32(ctx.r10.u64, emissive[0], emissive[1]);
    const uint32_t sp = ctx.r1.u32;
    emissive[2] = LoadBeF32(base, sp + 88u);
    emissive[3] = LoadBeF32(base, sp + 92u);
    const float spec_power = LoadBeF32(base, sp + 96u);
    const float opacity = static_cast<float>(ctx.f1.f64);
    const bool spec_enabled = LoadU8(base, sp + 111u) != 0u;
    const float blur_step[2] = {ctx.v1.f32[3], ctx.v1.f32[2]};
    const bool bypass_srgb = LoadU8(base, kBypassSrgbDecodeGlobalVa) != 0u;
    b.recorder().SetMaterial(false, ambient, diffuse, emissive, specular, spec_power, opacity,
                             blur_step, spec_enabled, bypass_srgb);
  }
  __imp__sub_82346910(ctx, base);
}

REX_FUNC(sub_82342270) {  // SetTexture
  auto& b = Ui4PassiveBridge::Instance();
  if (b.IsCaptureEnabled()) {
    const uint32_t stage = ctx.r4.u32;
    const uint32_t wrapper_va = ctx.r5.u32;
    const uint32_t res_va = wrapper_va != 0u ? LoadBe32(base, wrapper_va + 28u) : 0u;
    const uint32_t ctex_va =
        res_va != 0u ? LoadBe32(base, res_va + kTexResourceCTexPtrOffset) : 0u;
    const uint32_t d3dtex_va =
        ctex_va != 0u ? LoadBe32(base, ctex_va + kCTexD3D9PtrOffset) : 0u;

    bool matched_wmv_d3dtex = false;
    {
      auto& st = WmvState();
      std::lock_guard<std::mutex> lock(st.mutex);
      matched_wmv_d3dtex = (d3dtex_va != 0u && d3dtex_va == st.active_dst_d3dtex);
    }

    DecodedGuestTextureResource decoded{};
    bool tex_ready = false;
    if (!matched_wmv_d3dtex) {
      RegisterGuestTextureIfNeeded(base, res_va, decoded);
      tex_ready = decoded.ready;
    }

    bool is_wmv_target = matched_wmv_d3dtex;
    if (!is_wmv_target && res_va != 0u) {
      RegisteredUi4Texture existing{};
      if (b.textures().Resolve(static_cast<uint64_t>(res_va), existing) &&
          existing.kind == SHIFT_UI4_TEX_MOVIE_YUV) {
        is_wmv_target = true;
      }
    }

    if (is_wmv_target && res_va != 0u) {
      auto& st = WmvState();
      std::lock_guard<std::mutex> lock(st.mutex);
      auto& last_up = st.uploaded_frame_by_res_key[static_cast<uint64_t>(res_va)];
      (void)BindWmvTextureToResourceKey(b.textures(), static_cast<uint64_t>(res_va), st.width,
                                        st.height, st.rgba, st.last_converted_frames, last_up,
                                        st.path);
      tex_ready = true;
    }
    b.recorder().SetTexture(false, stage, static_cast<uint64_t>(res_va), tex_ready);
  }
  __imp__sub_82342270(ctx, base);
}

REX_FUNC(sub_823526B8) {  // ClearTexture
  auto& b = Ui4PassiveBridge::Instance();
  if (b.IsCaptureEnabled()) b.recorder().ClearTexture(false, ctx.r4.u32);
  __imp__sub_823526B8(ctx, base);
}

REX_FUNC(sub_82347538) {  // SetTextureColorOp
  auto& b = Ui4PassiveBridge::Instance();
  if (b.IsCaptureEnabled()) {
    b.recorder().SetTextureColorOp(false, ctx.r4.u32, ctx.r5.u32, ctx.r6.u32, ctx.r7.u32);
  }
  __imp__sub_82347538(ctx, base);
}

REX_FUNC(sub_823476E0) {  // SetTextureAlphaOp
  auto& b = Ui4PassiveBridge::Instance();
  if (b.IsCaptureEnabled()) {
    b.recorder().SetTextureAlphaOp(false, ctx.r4.u32, ctx.r5.u32, ctx.r6.u32, ctx.r7.u32);
  }
  __imp__sub_823476E0(ctx, base);
}

REX_FUNC(sub_8234B6B8) {  // [34] SetTextureSaturation
  auto& b = Ui4PassiveBridge::Instance();
  if (b.IsCaptureEnabled()) {
    b.recorder().SetTextureSaturation(false, ctx.r4.u32, static_cast<float>(ctx.f1.f64));
  }
  __imp__sub_8234B6B8(ctx, base);
}

REX_FUNC(sub_8234B638) {  // [36] SetTextureTransform
  auto& b = Ui4PassiveBridge::Instance();
  if (b.IsCaptureEnabled()) {
    float m[16]{};
    UnpackU64ToTwoF32(ctx.r5.u64, m[0], m[1]);
    UnpackU64ToTwoF32(ctx.r6.u64, m[2], m[3]);
    UnpackU64ToTwoF32(ctx.r7.u64, m[4], m[5]);
    UnpackU64ToTwoF32(ctx.r8.u64, m[6], m[7]);
    UnpackU64ToTwoF32(ctx.r9.u64, m[8], m[9]);
    UnpackU64ToTwoF32(ctx.r10.u64, m[10], m[11]);
    const uint32_t sp = ctx.r1.u32;
    m[12] = LoadBeF32(base, sp + 80u);
    m[13] = LoadBeF32(base, sp + 84u);
    m[14] = LoadBeF32(base, sp + 88u);
    m[15] = LoadBeF32(base, sp + 92u);
    b.recorder().SetTextureTransform(false, ctx.r4.u32, m);
  }
  __imp__sub_8234B638(ctx, base);
}

REX_FUNC(sub_82876840) {  // [37] ClearTextures
  auto& b = Ui4PassiveBridge::Instance();
  if (b.IsCaptureEnabled()) {
    b.recorder().ClearTextures(false);
  }
  __imp__sub_82876840(ctx, base);
}

REX_FUNC(sub_822F9D48) {  // DrawText (ELIDABLE)
  auto& b = Ui4PassiveBridge::Instance();
  if (b.IsCaptureEnabled()) {
    RecordedTextDraw text{};
    if (ReadTextRenderInfoFromGuest(base, ctx.r4.u32, text)) {
      text.xy_offset[0] = static_cast<float>(ctx.f1.f64);
      text.xy_offset[1] = static_cast<float>(ctx.f2.f64);
      b.recorder().DrawText(false, text);
    }
    if (b.ShouldElideXenosUi4Draw()) return;
  }
  __imp__sub_822F9D48(ctx, base);
}

REX_FUNC(sub_82354BD8) {  // SetWorldTransform
  const uint32_t self_va = ctx.r3.u32;
  __imp__sub_82354BD8(ctx, base);
  auto& b = Ui4PassiveBridge::Instance();
  if (b.IsCaptureEnabled()) {
    float m[16]{};
    const auto* raw = SafeHostPtr(base, self_va + kFfWorldOffset, 64u);
    if (raw != nullptr && DecodeBigEndianMat44(raw, 64u, m)) {
      b.recorder().SetWorldTransform(false, m);
    }
  }
}

REX_FUNC(sub_82399828) {  // SetViewTransform
  const uint32_t self_va = ctx.r3.u32;
  __imp__sub_82399828(ctx, base);
  auto& b = Ui4PassiveBridge::Instance();
  if (b.IsCaptureEnabled()) {
    float m[16]{};
    const auto* raw = SafeHostPtr(base, self_va + kFfViewOffset, 64u);
    if (raw != nullptr && DecodeBigEndianMat44(raw, 64u, m)) {
      b.recorder().SetViewTransform(false, m);
    }
  }
}

REX_FUNC(sub_823998F8) {  // SetProjTransform
  const uint32_t self_va = ctx.r3.u32;
  __imp__sub_823998F8(ctx, base);
  auto& b = Ui4PassiveBridge::Instance();
  if (b.IsCaptureEnabled()) {
    float m[16]{};
    const auto* raw = SafeHostPtr(base, self_va + kFfProjOffset, 64u);
    if (raw != nullptr && DecodeBigEndianMat44(raw, 64u, m)) {
      b.recorder().SetProjTransform(false, m);
    }
  }
}

REX_FUNC(sub_82877C98) {  // SetViewport (D3DVIEWPORT9 passed by value in r4/r5/r6)
  auto& b = Ui4PassiveBridge::Instance();
  if (b.IsCaptureEnabled()) {
    float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f, min_z = 0.0f, max_z = 1.0f;
    DecodePpcViewportRegisters(ctx.r4.u64, ctx.r5.u64, ctx.r6.u64, x, y, w, h, min_z, max_z);
    if (w > 0.0f && h > 0.0f && w <= 4096.0f && h <= 4096.0f) {
      g_tl_vp_w = static_cast<uint32_t>(w);
      g_tl_vp_h = static_cast<uint32_t>(h);
      b.recorder().SetViewport(false, x, y, w, h, min_z, max_z);
      const uint32_t vp_rt_mode = IsDigitalGaugeRtDimensions(g_tl_vp_w, g_tl_vp_h) ? 1u : 0u;
      b.recorder().SyncRenderTarget(vp_rt_mode, g_tl_vp_w, g_tl_vp_h);
    }
  }
  __imp__sub_82877C98(ctx, base);
}

REX_FUNC(sub_8287A640) {  // ResetState
  __imp__sub_8287A640(ctx, base);
  auto& b = Ui4PassiveBridge::Instance();
  if (b.IsCaptureEnabled()) {
    static constexpr float kIdent[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    b.recorder().SetWorldTransform(false, kIdent);
    b.recorder().SetViewTransform(false, kIdent);
    b.recorder().SetProjTransform(false, kIdent);
    b.recorder().ClearTextures(false);
    b.recorder().ResetLights(false);
  }
}

// CTextureResource lifecycle
REX_FUNC(sub_82869820) {  // CTextureResource::Load
  const uint32_t self_va = ctx.r3.u32;
  __imp__sub_82869820(ctx, base);
  if (Ui4PassiveBridge::Instance().IsCaptureEnabled()) {
    DecodedGuestTextureResource decoded{};
    RegisterGuestTextureIfNeeded(base, self_va, decoded);
  }
}

REX_FUNC(sub_82865E28) {  // CTextureResource::~dtor
  if (Ui4PassiveBridge::Instance().IsCaptureEnabled()) {
    Ui4PassiveBridge::Instance().textures().Unregister(static_cast<uint64_t>(ctx.r3.u32));
  }
  __imp__sub_82865E28(ctx, base);
}

// Helper: dispatch FM4's exact retail MovieFinishedEvent (event_id=13, state=1) from
// sub_8298FB40 lines 393..456 so listening UI4 screens (e.g. 1_C_INI_IE_LOADING waiting on
// ie_welcome_video.wmv) advance immediately when an FMV is skipped or user-canceled.
static void PostGuestMovieFinishedEvent(uint32_t cwm_va, PPCContext& ctx, uint8_t* base) {
  if (!cwm_va || !base) return;
  const uint64_t saved_r1 = ctx.r1.u64;
  const uint64_t saved_r3 = ctx.r3.u64;
  const uint64_t saved_r4 = ctx.r4.u64;
  const uint64_t saved_r5 = ctx.r5.u64;
  const uint64_t saved_r6 = ctx.r6.u64;
  const uint64_t saved_r7 = ctx.r7.u64;
  const uint64_t saved_r8 = ctx.r8.u64;
  const uint64_t saved_lr = ctx.lr;

  // Reserve a 128B aligned scratch stack frame for MovieEventHandle (r1+88).
  const uint32_t scratch_sp = static_cast<uint32_t>((saved_r1 - 128u) & ~0xFull);
  ctx.r1.u64 = scratch_sp;

  ctx.r3.u64 = 40u;
  __imp__sub_82853370(ctx, base);
  uint32_t ev_va = ctx.r3.u32;
  if (ev_va != 0u) {
    __imp__sub_8298AA58(ctx, base);
    ev_va = ctx.r3.u32;
  }
  if (ev_va != 0u) {
    ctx.r3.u64 = ev_va + 12u;
    ctx.r4.u64 = cwm_va + 16u;
    ctx.r5.u64 = 0u;
    ctx.r6.u64 = 0xFFFFFFFFu;
    __imp__sub_82339860(ctx, base);

    __imp__sub_822A4038(ctx, base);
    const uint32_t bus_va = ctx.r3.u32;
    if (bus_va != 0u) {
      ctx.r3.u64 = scratch_sp + 88u;
      ctx.r4.u64 = ev_va;
      __imp__sub_82440430(ctx, base);
      const uint32_t handle_va = ctx.r3.u32;

      ctx.r3.u64 = bus_va;
      ctx.r4.u64 = 13u;  // MovieEvent
      ctx.r5.u64 = 1u;   // Finished
      ctx.r6.u64 = 0u;
      ctx.r7.u64 = handle_va;
      ctx.r8.u64 = 0u;
      __imp__sub_82947780(ctx, base);
    }
  }

  ctx.r1.u64 = saved_r1;
  ctx.r3.u64 = saved_r3;
  ctx.r4.u64 = saved_r4;
  ctx.r5.u64 = saved_r5;
  ctx.r6.u64 = saved_r6;
  ctx.r7.u64 = saved_r7;
  ctx.r8.u64 = saved_r8;
  ctx.lr = saved_lr;
}

// Helper: stop an active CWMVMovie cleanly when universal FMV button-skip triggers.
static bool TryUniversalFmvCancel(uint32_t self_va, PPCContext& ctx, uint8_t* base) {
  if (!self_va || !base) return false;
  const uint32_t playing_handle = LoadBe32(base, self_va + 4u);
  if (playing_handle == 0u) return false;
  if (!crimson::guest_native::PollUniversalFmvSkipEdge(self_va)) return false;

  std::string path;
  ReadGuestMsvcString(base, self_va + 16u, path, 256u);

  const uint64_t saved_r3 = ctx.r3.u64;
  const uint64_t saved_r4 = ctx.r4.u64;
  const uint64_t saved_lr = ctx.lr;

  ctx.r3.u64 = self_va;
  __imp__sub_82988B10(ctx, base);

  PostGuestMovieFinishedEvent(self_va, ctx, base);

  const uint32_t wait_va = crimson::guest_native::FindActiveWaitMovieForCwm(self_va);
  if (wait_va != 0u) {
    ctx.r3.u64 = wait_va;
    ctx.r4.u64 = 4u;  // DONE
    __imp__sub_8246E538(ctx, base);
  }

  ctx.r3.u64 = saved_r3;
  ctx.r4.u64 = saved_r4;
  ctx.lr = saved_lr;

  {
    auto& st = WmvState();
    std::lock_guard<std::mutex> lock(st.mutex);
    st.cwm_va = 0u;
    st.active_dst_d3dtex = 0u;
    st.last_converted_frames = 0u;
    st.width = 0u;
    st.height = 0u;
    st.path.clear();
    st.rgba.clear();
    st.uploaded_frame_by_res_key.clear();
  }
  ftb::CloseNativeFmv();
  crimson::guest_native::OnFmvStopped(self_va);
  crimson::diagnostics::RecordEvent("fmv.stopped", {{"reason", "user_skip"}, {"path", path}});
  return true;
}

// CWMVMovie & CUIMovieRenderer (native WMV9 FMV + UI4 texture capture)
REX_FUNC(sub_8298F8E8) {  // CWMVMovie::Open (vt[1]; r4 = const std::string* path)
  const uint32_t self_va = ctx.r3.u32;
  const uint32_t arg_path_va = ctx.r4.u32;
  std::string pre_path;
  bool got_pre = false;
  if (arg_path_va != 0u) {
    got_pre = ReadGuestMsvcString(base, arg_path_va, pre_path, 256u) && !pre_path.empty();
    if (!got_pre) {
      got_pre = ReadGuestCString(base, arg_path_va, pre_path, 256u) && !pre_path.empty();
    }
  }
  if (got_pre && crimson::guest_native::ShouldSkipIntroFmvPath(pre_path.c_str())) {
    // Copy path into self+16 so MovieFinishedEvent carries the exact skipped path.
    if (self_va != 0u && arg_path_va != 0u) {
      const uint64_t saved_r3 = ctx.r3.u64;
      const uint64_t saved_r4 = ctx.r4.u64;
      const uint64_t saved_r5 = ctx.r5.u64;
      const uint64_t saved_r6 = ctx.r6.u64;
      const uint64_t saved_lr = ctx.lr;
      ctx.r3.u64 = self_va + 16u;
      ctx.r4.u64 = arg_path_va;
      ctx.r5.u64 = 0u;
      ctx.r6.u64 = 0xFFFFFFFFu;
      __imp__sub_82339860(ctx, base);
      ctx.r3.u64 = saved_r3;
      ctx.r4.u64 = saved_r4;
      ctx.r5.u64 = saved_r5;
      ctx.r6.u64 = saved_r6;
      ctx.lr = saved_lr;
      PostGuestMovieFinishedEvent(self_va, ctx, base);
    }
    ftb::ObserveMovieOpened(pre_path, true);
    crimson::diagnostics::RecordEvent("boot.intro_fmv_skipped",
                                      {{"hook", "sub_8298F8E8"}, {"path", pre_path}});
    ctx.r3.u64 = 0u;
    return;
  }
  __imp__sub_8298F8E8(ctx, base);
  std::string path;
  if (ReadGuestMsvcString(base, self_va + 16u, path, 256u) && !path.empty()) {
    const bool skip = crimson::guest_native::ShouldSkipIntroFmvPath(path.c_str());
    ftb::ObserveMovieOpened(path, skip);
    if (skip) {
      PostGuestMovieFinishedEvent(self_va, ctx, base);
      crimson::diagnostics::RecordEvent("boot.intro_fmv_skipped",
                                        {{"hook", "sub_8298F8E8"}, {"path", path}});
      ctx.r3.u64 = 0u;
    } else if (ctx.r3.u32 != 0u) {
      crimson::guest_native::OnFmvOpened(self_va, path);
    }
  }
}

REX_FUNC(sub_8298A8A0) {  // CWMVMovie::Play (vt[2])
  const uint32_t self_va = ctx.r3.u32;
  std::string path;
  if (self_va != 0u && ReadGuestMsvcString(base, self_va + 16u, path, 256u) &&
      crimson::guest_native::ShouldSkipIntroFmvPath(path.c_str())) {
    crimson::diagnostics::RecordEvent("boot.intro_fmv_skipped",
                                      {{"hook", "sub_8298A8A0"}, {"path", path}});
    ctx.r3.u64 = 0u;
    return;
  }
  __imp__sub_8298A8A0(ctx, base);
  if (ctx.r3.u32 != 0u && !path.empty()) {
    crimson::guest_native::OnFmvOpened(self_va, path);
  }
}

REX_FUNC(sub_823A9740) {  // CWMVMovie::IsPlaying (vt[5])
  const uint32_t self_va = ctx.r3.u32;
  if (TryUniversalFmvCancel(self_va, ctx, base)) {
    ctx.r3.u64 = 0u;
    return;
  }
  __imp__sub_823A9740(ctx, base);
}

REX_FUNC(sub_8298FE60) {  // CWMVMovie::Update (vt[9])
  const uint32_t self_va = ctx.r3.u32;
  if (TryUniversalFmvCancel(self_va, ctx, base)) {
    return;
  }
  __imp__sub_8298FE60(ctx, base);
}

REX_FUNC(sub_8298FB40) {  // CWMVMovie::RenderFrame (vt[7])
  const uint32_t self_va = ctx.r3.u32;
  if (TryUniversalFmvCancel(self_va, ctx, base)) {
    return;
  }
  __imp__sub_8298FB40(ctx, base);
  if (Ui4PassiveBridge::Instance().IsCaptureEnabled()) {
    CaptureGuestWmvFrame(self_va, base);
  }
}

REX_FUNC(sub_82992048) {  // CWMVMovie::RenderToTexture (vt[21], r3=CWMVMovie*, r4=dst_d3dtex*)
  auto& b = Ui4PassiveBridge::Instance();
  if (b.IsCaptureEnabled()) {
    RecordGuestWmvRenderTarget(ctx.r3.u32, ctx.r4.u32, base);
    if (b.ShouldElideXenosUi4Draw()) return;
  }
  __imp__sub_82992048(ctx, base);
}

REX_FUNC(sub_8298FFA8) {  // CWMVMovie::RenderYuvToD3DTexture (r3=CWMVMovie*, r4=dst_d3dtex*)
  auto& b = Ui4PassiveBridge::Instance();
  if (b.IsCaptureEnabled()) {
    RecordGuestWmvRenderTarget(ctx.r3.u32, ctx.r4.u32, base);
    if (b.ShouldElideXenosUi4Draw()) return;
  }
  __imp__sub_8298FFA8(ctx, base);
}

REX_FUNC(sub_82988B10) {  // CWMVMovie::Stop (vt[3])
  const uint32_t self_va = ctx.r3.u32;
  std::string stopped_path;
  bool had_active = false;
  {
    auto& st = WmvState();
    std::lock_guard<std::mutex> lock(st.mutex);
    had_active = (st.cwm_va != 0u) || !st.path.empty();
    stopped_path = st.path;
    st.cwm_va = 0u;
    st.active_dst_d3dtex = 0u;
    st.last_converted_frames = 0u;
    st.width = 0u;
    st.height = 0u;
    st.path.clear();
    st.rgba.clear();
    st.uploaded_frame_by_res_key.clear();
  }
  if (!had_active && self_va != 0u && LoadBe32(base, self_va + 4u) != 0u) {
    had_active = true;
    ReadGuestMsvcString(base, self_va + 16u, stopped_path, 256u);
  }
  ftb::CloseNativeFmv();
  crimson::guest_native::OnFmvStopped(self_va);
  if (had_active) {
    crimson::diagnostics::RecordEvent("fmv.stopped",
                                      {{"reason", "guest_stop"}, {"path", stopped_path}});
  }
  __imp__sub_82988B10(ctx, base);
}

REX_FUNC(sub_824AE8B0) {  // CUIMovieRenderer::Render
  auto& b = Ui4PassiveBridge::Instance();
  if (b.IsCaptureEnabled()) {
    const float rect[4] = {0.0f, 0.0f, 1280.0f, 720.0f};
    std::string label;
    {
      auto& st = WmvState();
      std::lock_guard<std::mutex> lock(st.mutex);
      label = st.path;
    }
    b.recorder().RecordCustomMovie(static_cast<uint64_t>(ctx.r3.u32), label, rect, 1.0f);
    if (b.ShouldElideXenosUi4Draw()) return;
  }
  __imp__sub_824AE8B0(ctx, base);
}

// Bounded custom UI4 renderers
REX_FUNC(sub_8235EC80) {  // CUIMinimapRenderer::Render
  auto& b = Ui4PassiveBridge::Instance();
  if (b.IsCaptureEnabled()) {
    const float rect[4] = {0.0f, 0.0f, 193.0f, 186.0f};
    b.recorder().RecordCustomMap(static_cast<uint64_t>(ctx.r3.u32), rect);
    if (b.ShouldElideXenosUi4Draw()) return;
  }
  __imp__sub_8235EC80(ctx, base);
}

REX_FUNC(sub_824CCC48) {  // CUI4PresentationRenderer::Render
  auto& b = Ui4PassiveBridge::Instance();
  if (b.IsCaptureEnabled()) {
    const float rect[4] = {0.0f, 0.0f, 1280.0f, 720.0f};
    b.recorder().RecordCustomPresentation(static_cast<uint64_t>(ctx.r3.u32), rect);
  }
  __imp__sub_824CCC48(ctx, base);
}

// Retire last 2 true Xenos GPU->CPU readbacks in Stage 5 Zero-Xenos mode
REX_FUNC(sub_82843648) {  // CLiveryRenderManager::ReadbackLivery
  auto& b = Ui4PassiveBridge::Instance();
  if (b.IsCaptureEnabled()) {
    const uint32_t dim = LoadBe32(base, ctx.r3.u32 + 60u);
    b.recorder().RecordOffscreenRtt(dim, "LivRenderTexture", static_cast<uint64_t>(ctx.r3.u32));
    if (ftb::IsStage5ZeroXenosActive()) {
      (void)ftb::ComposeCarLiveryNative(static_cast<uint64_t>(ctx.r3.u32), 0xFFFFFFu,
                                        dim > 0u ? dim : 1024u, dim > 0u ? dim : 1024u, nullptr,
                                        0u);
      return;  // Avoid Xenos LockRect (0x826E4C00) GPU->CPU readback in Stage 5
    }
  }
  __imp__sub_82843648(ctx, base);
}

REX_FUNC(sub_823D32C0) {  // CCarThumbnailManager::RenderThumbnail
  auto& b = Ui4PassiveBridge::Instance();
  if (b.IsCaptureEnabled()) {
    b.recorder().RecordOffscreenRtt(302u, "UIThumbnail", static_cast<uint64_t>(ctx.r3.u32));
    if (ftb::IsStage5ZeroXenosActive()) {
      std::vector<uint8_t> rgba;
      const uint32_t car_id = LoadBe32(base, ctx.r3.u32 + 4u);
      (void)ftb::RenderCarThumbnailRgba(static_cast<int32_t>(car_id), nullptr, 302u, 256u, 128u,
                                        static_cast<uint64_t>(ctx.r3.u32), rgba);
      return;  // Avoid Xenos thumbnail GPU->CPU readback in Stage 5
    }
  }
  __imp__sub_823D32C0(ctx, base);
}

}  // extern "C"
