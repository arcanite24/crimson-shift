// Crimson Shift - Native ForzaTech Vulkan 1.3 bridge (FM4 USA Retail TU v4, ABI v26).
//
// Wave 2: Render ABI v26 (SHIFT_TITLE_FM4) + M2 guest-authoritative lighting/IBL/SH/
// Multi-TOD (sub_823339F0 + CTrackPresentation+1600/+5200) + M3 FPVS 0x1B/.pvspatch PVS,
// CWorldCollObjMan/CGameCollObjMan smashables (ZERO spatial hide-spheres), and
// CRaceLineRenderData driving line.
//
// MANDATORY CONTRACT: All TU4 guest hooks are strictly read-only observers calling
// the original TU4 function; `crimson_guest_native_scene_cull` remains OFF until
// Layer-1/4 visibility equivalence passes across suites.

#include "native_renderer/forzatech_bridge/forzatech_bridge.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include <rex/cvar.h>
#include <rex/filesystem.h>
#include <rex/logging.h>
#include <rex/memory.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>
#include <rex/system/interfaces/graphics.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xmemory.h>

#include "diagnostics.h"
#include "diagnostics/cpu_profiler.h"
#include "diagnostics/frame_profiler.h"
#include "guest_native/guest_native.h"
#include "guest_native/loading_screen.h"
#include "fm4_render_test.h"
#include "head_tracking/head_tracking.h"
#include "hud_toggle.h"
#include "native_audio/fm4_audio_policy.h"
#include "native_audio/forzatech_audio_bridge.h"
#include "native_renderer/forzatech_bridge/bridge_view_policy.h"
#include "native_renderer/forzatech_bridge/coherent_pose_snapshot.h"
#include "native_renderer/forzatech_bridge/ui4_stream_latch.h"
#include "native_renderer/ui4_bridge/ui4_passive_hooks.h"

namespace crimson::guest_native::ui4_passive {
void FlushUi4FrameForVdSwap(uint64_t source_frame_seq);
}
#include "native_renderer/forzatech_bridge/fm4_promotion_m8.h"
#include "native_renderer/forzatech_bridge/parity_bundle_writer.h"
#include "stall_dump.h"
#include "telemetry/forza_dash.h"
#include "telemetry/telemetry_out.h"
#include "ui4_screen_logger.h"

#if defined(CRIMSON_SHIFT_HAS_FORZATECH_RENDER) && CRIMSON_SHIFT_HAS_FORZATECH_RENDER
#include <shift/forzatech_render_api.h>
#include <vulkan/vulkan.h>

#include "native_renderer/forzatech_bridge/fm4_auth_lighting.h"
#include "native_renderer/forzatech_bridge/fm4_bridge_config.h"
#include "native_renderer/forzatech_bridge/fm4_cars_m4.h"
#include "native_renderer/forzatech_bridge/fm4_hud_m6.h"
#include "native_renderer/forzatech_bridge/fm4_vfx_m5.h"
#include "native_renderer/forzatech_bridge/fm4_world_oids.h"
#endif

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#else
#include <dlfcn.h>
#endif

REXCVAR_DEFINE_STRING(crimson_native_renderer, "native", "Crimson Native Renderer",
                      "Active 3D renderer backend: 'native' (promoted Shift Engine ForzaTech "
                      "Vulkan 1.3 default) or 'xenos' (legacy reference)")
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
REXCVAR_DEFINE_UINT32(crimson_native_renderer_bypass_stage, 5, "Crimson Native Renderer",
                      "Native ForzaTech Xenos bypass stage (0=off, 1..5; 5=zero-Xenos full lifecycle)")
    .range(0u, 5u)
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
REXCVAR_DEFINE_UINT32(crimson_native_renderer_quality, 4, "Crimson Native Renderer",
                      "Native ForzaTech quality preset (0=Low .. 4=Retail Pure, 5=Custom, 6=NextGen)")
    .range(0u, 6u)
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
REXCVAR_DEFINE_UINT32(crimson_native_renderer_compare, 0, "Crimson Native Renderer",
                      "Lockstep Xenos vs Native compare mode (0=off, 1..5)")
    .range(0u, 5u)
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
REXCVAR_DEFINE_DOUBLE(crimson_native_renderer_compare_split, 0.5, "Crimson Native Renderer",
                      "Horizontal split ratio [0.05..0.95] for compare modes")
    .range(0.05, 0.95)
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
REXCVAR_DEFINE_STRING(crimson_native_renderer_dll, "", "Crimson Native Renderer",
                      "Override path to shift_forzatech_render shared library")
    .lifecycle(rex::cvar::Lifecycle::kRequiresRestart);
REXCVAR_DEFINE_UINT32(crimson_native_renderer_msaa, 2, "Crimson Native Renderer",
                      "Native ForzaTech MSAA sample count (1, 2, or 4)")
    .range(1u, 4u)
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
REXCVAR_DEFINE_UINT32(crimson_native_renderer_shadow_size, 2048, "Crimson Native Renderer",
                      "Native ForzaTech shadow map resolution (0, 1024, 2048, 4096)")
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
REXCVAR_DEFINE_UINT32(crimson_native_renderer_shadow_cascades, 3, "Crimson Native Renderer",
                      "Native ForzaTech shadow cascade count (2 or 3)")
    .range(2u, 3u)
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
REXCVAR_DEFINE_DOUBLE(crimson_native_anisotropy, 8.0, "Crimson Native Renderer",
                      "Native ForzaTech texture anisotropy (1..16)")
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
REXCVAR_DEFINE_UINT32(crimson_native_target_width, 0, "Crimson Native Renderer",
                      "Native ForzaTech render target width override (0 = swapchain)")
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
REXCVAR_DEFINE_UINT32(crimson_native_target_height, 0, "Crimson Native Renderer",
                      "Native ForzaTech render target height override (0 = swapchain)")
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
REXCVAR_DEFINE_UINT32(crimson_native_render_scale_pct, 100, "Crimson Native Renderer",
                      "Native ForzaTech internal render scale percentage (50..200)")
    .range(50u, 200u)
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
REXCVAR_DEFINE_BOOL(crimson_native_negate_world_z, false, "Crimson Native Renderer",
                    "Negate world Z coordinates when building Vulkan view-projection")
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
// Wave P5: Full ABI v30 granular graphics toggles exposed in F6 GRAPHICS tab.
REXCVAR_DEFINE_UINT32(crimson_native_vrs, 0, "Crimson Native Renderer",
                      "Variable Rate Shading (0=Off, 1=On)")
    .range(0u, 1u)
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
REXCVAR_DEFINE_STRING(crimson_native_pose_trace_path, "", "Crimson Native Renderer",
                      "Optional JSON output path for per-frame car/camera pose coherence trace")
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
REXCVAR_DEFINE_UINT32(crimson_native_hdr_aa, 0, "Crimson Native Renderer",
                      "HDR AA Resolve mode (0=LinearMSAA, 1=TonemapMSAA, 2=TAA, 3=UpscalerNativeAA)")
    .range(0u, 3u)
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
REXCVAR_DEFINE_UINT32(crimson_native_rt_mode, 0, "Crimson Native Renderer",
                      "Ray tracing mode (0=Off, 1=Hybrid, 2=PathTrace)")
    .range(0u, 2u)
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
REXCVAR_DEFINE_UINT32(crimson_native_rt_bounces, 1, "Crimson Native Renderer",
                      "Ray tracing bounces (1..4)")
    .range(1u, 4u)
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
REXCVAR_DEFINE_UINT32(crimson_native_rt_spp, 1, "Crimson Native Renderer",
                      "Ray tracing samples per pixel (1..4)")
    .range(1u, 4u)
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
REXCVAR_DEFINE_BOOL(crimson_native_rt_denoise, true, "Crimson Native Renderer",
                    "Enable ray tracing spatial-temporal denoiser")
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
REXCVAR_DEFINE_UINT32(crimson_native_ssao, 0, "Crimson Native Renderer",
                      "SSAO quality (0=Off, 1=Low, 2=Med, 3=High)")
    .range(0u, 3u)
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
REXCVAR_DEFINE_UINT32(crimson_native_ssr, 0, "Crimson Native Renderer",
                      "Screen-space reflections (0=Off, 1=Low, 2=High)")
    .range(0u, 2u)
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
REXCVAR_DEFINE_UINT32(crimson_native_volumetric_fog, 0, "Crimson Native Renderer",
                      "Volumetric fog quality (0=Off, 1=Low, 2=High)")
    .range(0u, 2u)
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
REXCVAR_DEFINE_UINT32(crimson_native_tonemapper, 0, "Crimson Native Renderer",
                      "Tonemapper (0=Hable, 1=ACES, 2=AgX, 3=Reinhard)")
    .range(0u, 3u)
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
REXCVAR_DEFINE_UINT32(crimson_native_weather_quality, 0, "Crimson Native Renderer",
                      "Dynamic weather tier (0=Off, 1=Wetness, 2=Puddles, 3=Full)")
    .range(0u, 3u)
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
REXCVAR_DEFINE_UINT32(crimson_native_weather_preset, 0, "Crimson Native Renderer",
                      "Weather preset (0=Dry, 1=Dynamic, 2=Overcast, 3=Rain, 4=Storm)")
    .range(0u, 4u)
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
REXCVAR_DEFINE_UINT32(crimson_native_atmosphere_quality, 0, "Crimson Native Renderer",
                      "Atmosphere tier (0=Retail, 1=RayleighMie, 2=Full)")
    .range(0u, 2u)
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
REXCVAR_DEFINE_UINT32(crimson_native_cloud_shadows, 0, "Crimson Native Renderer",
                      "Cloud shadows (0=Off, 1=SingleLayer, 2=DualLayer)")
    .range(0u, 2u)
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
REXCVAR_DEFINE_UINT32(crimson_native_pbr_ibl_quality, 0, "Crimson Native Renderer",
                      "PBR/IBL quality (0=Retail, 1=SpecAA+Fresnel, 2=Full)")
    .range(0u, 2u)
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
REXCVAR_DEFINE_UINT32(crimson_native_foliage_quality, 0, "Crimson Native Renderer",
                      "Foliage quality (0=Retail, 1=SSS, 2=SSS+Wind)")
    .range(0u, 2u)
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
REXCVAR_DEFINE_UINT32(crimson_native_bloom_grading, 0, "Crimson Native Renderer",
                      "Bloom & grading mode (0=Retail, 1=DualBand, 2=Full)")
    .range(0u, 2u)
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
REXCVAR_DEFINE_UINT32(crimson_native_headlight_shadows, 0, "Crimson Native Renderer",
                      "Headlight shadows (0=Off, 1=Player, 2=PlayerAndNearest)")
    .range(0u, 2u)
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
REXCVAR_DEFINE_UINT32(crimson_native_water_quality, 0, "Crimson Native Renderer",
                      "Water shader quality (0=Retail, 1=Enhanced)")
    .range(0u, 1u)
    .lifecycle(rex::cvar::Lifecycle::kHotReload);

namespace crimson::native_renderer::forzatech_bridge {
namespace {

std::atomic<uint64_t> g_vdswap_seq{0u};

// Safe big-endian guest virtual memory helpers (never dereference unmapped pages).
// Per-thread 32-slot direct-mapped 4 KiB page cache keyed by (mem, vdswap_seq, page)
// eliminates ~76,000 global_critical_region mutex acquisitions/frame in QueryRangeAccess
// while still validating every touched 4 KiB page on every new frame.
inline bool GuestPageReadableCached(rex::memory::Memory* mem, uint32_t page_4k) {
  struct PageSlot {
    const rex::memory::Memory* mem = nullptr;
    uint64_t seq = UINT64_MAX;
    uint32_t page = 0u;
    bool readable = false;
  };
  thread_local PageSlot cache[64]{};
  const uint64_t seq = g_vdswap_seq.load(std::memory_order_relaxed);
  auto& slot = cache[(page_4k ^ (page_4k >> 6)) & 63u];
  if (slot.mem == mem && slot.seq == seq && slot.page == page_4k) {
    return slot.readable;
  }
  const uint32_t base_addr = page_4k << 12;
  auto* heap = mem->LookupHeap(base_addr);
  bool ok = false;
  if (heap) {
    const auto acc = heap->QueryRangeAccess(base_addr, base_addr + 0xFFFu);
    ok = (acc == rex::memory::PageAccess::kReadOnly ||
          acc == rex::memory::PageAccess::kReadWrite ||
          acc == rex::memory::PageAccess::kExecuteReadOnly ||
          acc == rex::memory::PageAccess::kExecuteReadWrite);
  }
  slot.mem = mem;
  slot.seq = seq;
  slot.page = page_4k;
  slot.readable = ok;
  return ok;
}

inline bool GuestRangeReadable(rex::memory::Memory* mem, uint32_t addr, uint32_t size) {
  if (!mem || addr < 0x10000u || size == 0u) return false;
  const uint64_t end = uint64_t(addr) + uint64_t(size) - 1ull;
  if (end > 0xFFFFFFFFull) return false;
  const uint32_t p0 = addr >> 12;
  const uint32_t p1 = static_cast<uint32_t>(end >> 12);
  if (p0 == p1) {
    return GuestPageReadableCached(mem, p0);
  }
  if (p1 - p0 <= 8u) {
    for (uint32_t p = p0; p <= p1; ++p) {
      if (!GuestPageReadableCached(mem, p)) return false;
    }
    return true;
  }
  auto* heap = mem->LookupHeap(addr);
  if (!heap) return false;
  const auto acc = heap->QueryRangeAccess(addr, static_cast<uint32_t>(end));
  return acc == rex::memory::PageAccess::kReadOnly ||
         acc == rex::memory::PageAccess::kReadWrite ||
         acc == rex::memory::PageAccess::kExecuteReadOnly ||
         acc == rex::memory::PageAccess::kExecuteReadWrite;
}

inline bool SafeReadGuestU8(rex::memory::Memory* mem, uint32_t addr, uint8_t& out) {
  if (!GuestRangeReadable(mem, addr, 1u)) return false;
  out = *mem->TranslateVirtual<const uint8_t*>(addr);
  return true;
}

inline bool SafeReadGuestU16(rex::memory::Memory* mem, uint32_t addr, uint16_t& out) {
  if (!GuestRangeReadable(mem, addr, 2u)) return false;
  const auto* p = mem->TranslateVirtual<const uint8_t*>(addr);
  out = (uint16_t(p[0]) << 8) | uint16_t(p[1]);
  return true;
}

inline bool SafeReadGuestU32(rex::memory::Memory* mem, uint32_t addr, uint32_t& out) {
  if (!GuestRangeReadable(mem, addr, 4u)) return false;
  const auto* p = mem->TranslateVirtual<const uint8_t*>(addr);
  out = (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | uint32_t(p[3]);
  return true;
}

inline bool SafeReadGuestF32(rex::memory::Memory* mem, uint32_t addr, float& out) {
  uint32_t bits = 0u;
  if (!SafeReadGuestU32(mem, addr, bits)) return false;
  std::memcpy(&out, &bits, sizeof(out));
  return true;
}

inline bool SafeReadGuestMat4(rex::memory::Memory* mem, uint32_t addr, float out[16]) {
  if (!GuestRangeReadable(mem, addr, 64u)) return false;
  for (uint32_t i = 0u; i < 16u; ++i) {
    if (!SafeReadGuestF32(mem, addr + i * 4u, out[i]) || !std::isfinite(out[i])) return false;
  }
  return true;
}

// Converts FM4 CPresentationView row-vector world-to-camera matrix (view + 80) +
// projection matrix (view + 208) into ShiftFrameDesc's Vulkan reversed-Z clip-from-world.
bool BuildVulkanVpFromGuestView(const float v_guest[16], const float p_guest[16],
                                bool negate_world_z, double out_vp[16], double out_eye[3],
                                float& out_fov_y, float& out_near, float& out_far,
                                float& out_proj00, float& out_proj11,
                                float override_fov_y = 0.0f, double override_aspect = 0.0,
                                const crimson::head_tracking::Pose* ht_pose = nullptr) {
  const double zs = negate_world_z ? -1.0 : 1.0;
  double rx = v_guest[0], ry = v_guest[4], rz = v_guest[8] * zs, rt = v_guest[12];
  double ux = v_guest[1], uy = v_guest[5], uz = v_guest[9] * zs, ut = v_guest[13];
  double fx = v_guest[2], fy = v_guest[6], fz = v_guest[10] * zs, ft = v_guest[14];
  const double r2 = rx * rx + ry * ry + rz * rz;
  const double u2 = ux * ux + uy * uy + uz * uz;
  const double f2 = fx * fx + fy * fy + fz * fz;
  if (r2 < 0.25 || r2 > 4.0 || u2 < 0.25 || u2 > 4.0 || f2 < 0.25 || f2 > 4.0) return false;

  out_eye[0] = -(rt * rx + ut * ux + ft * fx);
  out_eye[1] = -(rt * ry + ut * uy + ft * fy);
  out_eye[2] = -(rt * rz + ut * uz + ft * fz);
  const double e2 =
      out_eye[0] * out_eye[0] + out_eye[1] * out_eye[1] + out_eye[2] * out_eye[2];
  if (!std::isfinite(e2) || e2 > 1.0e11) return false;

  if (ht_pose != nullptr) {
    float r_f[3] = {float(rx), float(ry), float(rz)};
    float u_f[3] = {float(ux), float(uy), float(uz)};
    float f_f[3] = {float(fx), float(fy), float(fz)};
    float e_f[3] = {float(out_eye[0]), float(out_eye[1]), float(out_eye[2])};
    crimson::head_tracking::ApplyPoseToCockpitCamera(*ht_pose, r_f, u_f, f_f, e_f);
    rx = r_f[0]; ry = r_f[1]; rz = r_f[2];
    ux = u_f[0]; uy = u_f[1]; uz = u_f[2];
    fx = f_f[0]; fy = f_f[1]; fz = f_f[2];
    out_eye[0] = e_f[0]; out_eye[1] = e_f[1]; out_eye[2] = e_f[2];
    rt = -(rx * out_eye[0] + ry * out_eye[1] + rz * out_eye[2]);
    ut = -(ux * out_eye[0] + uy * out_eye[1] + uz * out_eye[2]);
    ft = -(fx * out_eye[0] + fy * out_eye[1] + fz * out_eye[2]);
  }

  // Derive FOV, aspect, near, far directly from verified CPresentationView + 208 proj matrix.
  double f = std::fabs(double(p_guest[5]));
  double aspect = 16.0 / 9.0;
  if (f > 0.1 && f < 50.0) {
    out_fov_y = static_cast<float>(2.0 * std::atan(1.0 / f));
    const double p0 = std::fabs(double(p_guest[0]));
    if (p0 > 0.05 && p0 < 50.0) {
      aspect = std::clamp(f / p0, 0.5, 4.0);
    }
  } else {
    out_fov_y = 60.0f * 3.14159265f / 180.0f;
    f = 1.0 / std::tan(double(out_fov_y) * 0.5);
  }
  if (override_fov_y > 0.05f && override_fov_y < 3.0f) {
    out_fov_y = override_fov_y;
    f = 1.0 / std::tan(double(out_fov_y) * 0.5);
  }
  if (override_aspect > 0.25 && override_aspect < 8.0) {
    aspect = override_aspect;
  }

  double zn = 0.25;
  double zf = 20000.0;
  const double p10 = std::fabs(double(p_guest[10]));
  const double p14 = std::fabs(double(p_guest[14]));
  if (p14 > 1e-5 && std::isfinite(p10) && std::isfinite(p14)) {
    if (p10 >= 0.99 && p10 < 10.0) {
      zn = std::clamp(p14 / p10, 0.05, 5.0);
      zf = (p10 > 1.00001) ? std::clamp(p14 / (p10 - 1.0), 500.0, 50000.0) : 20000.0;
    } else if (p10 > 1e-6 && p10 < 0.25) {
      zn = std::clamp(p14 / (1.0 + p10), 0.05, 5.0);
      zf = std::clamp(p14 / p10, 500.0, 50000.0);
    }
  }
  out_near = static_cast<float>(zn);
  out_far = static_cast<float>(zf);

  double view[16]{};
  view[0] = rx;
  view[4] = ry;
  view[8] = rz;
  view[12] = rt;
  view[1] = ux;
  view[5] = uy;
  view[9] = uz;
  view[13] = ut;
  view[2] = -fx;
  view[6] = -fy;
  view[10] = -fz;
  view[14] = -ft;
  view[15] = 1.0;

  double proj[16]{};
  proj[0] = f / aspect;
  proj[5] = -f;
  // Xbox 360 D3D9 half-pixel center (-0.5 guest px at 1280x720).
  proj[8] = 1.0 / 1280.0;
  proj[9] = 1.0 / 720.0;
  proj[10] = zn / (zf - zn);
  proj[11] = -1.0;
  proj[14] = (zf * zn) / (zf - zn);
  out_proj00 = static_cast<float>(proj[0]);
  out_proj11 = static_cast<float>(proj[5]);

  for (int c = 0; c < 4; ++c) {
    for (int r = 0; r < 4; ++r) {
      out_vp[c * 4 + r] = proj[0 * 4 + r] * view[c * 4 + 0] + proj[1 * 4 + r] * view[c * 4 + 1] +
                          proj[2 * 4 + r] * view[c * 4 + 2] + proj[3 * 4 + r] * view[c * 4 + 3];
    }
  }
  return true;
}

#if defined(CRIMSON_SHIFT_HAS_FORZATECH_RENDER) && CRIMSON_SHIFT_HAS_FORZATECH_RENDER

struct RenderApi {
#if defined(_WIN32)
  HMODULE handle = nullptr;
#else
  void* handle = nullptr;
#endif
  decltype(&shift_render_create) create = nullptr;
  decltype(&shift_render_destroy) destroy = nullptr;
  decltype(&shift_render_mount_content) mount_content = nullptr;
  decltype(&shift_render_set_world) set_world = nullptr;
  decltype(&shift_render_prewarm_ex) prewarm_ex = nullptr;
  decltype(&shift_render_prime_spawn) prime_spawn = nullptr;
  decltype(&shift_render_reset_auto_exposure) reset_auto_exposure = nullptr;
  decltype(&shift_render_get_title_caps) get_title_caps = nullptr;
  decltype(&shift_render_record_frame) record_frame = nullptr;
  decltype(&shift_render_record_hud_overlay) record_hud_overlay = nullptr;
  decltype(&shift_render_set_graphics) set_graphics = nullptr;
  decltype(&shift_render_set_quality) set_quality = nullptr;
  decltype(&shift_render_get_debug_stats) get_debug_stats = nullptr;
  decltype(&shift_render_dump_frame_manifest) dump_frame_manifest = nullptr;
  decltype(&shift_render_get_parity_summary) get_parity_summary = nullptr;
  decltype(&shift_render_has_car_asset) has_car_asset = nullptr;
  decltype(&shift_render_prewarm_car) prewarm_car = nullptr;
  decltype(&shift_render_set_car_livery_blocks) set_car_livery_blocks = nullptr;
  decltype(&shift_render_set_car_livery_rgba) set_car_livery_rgba = nullptr;
  decltype(&shift_render_compose_car_livery) compose_car_livery = nullptr;
  decltype(&shift_render_clear_car_livery) clear_car_livery = nullptr;
  decltype(&shift_render_set_car_digital_gauge_blocks) set_car_digital_gauge_blocks = nullptr;
  decltype(&shift_render_set_car_digital_gauge_rgba) set_car_digital_gauge_rgba = nullptr;
  decltype(&shift_render_clear_car_digital_gauge) clear_car_digital_gauge = nullptr;
  decltype(&shift_render_set_car_damage_ex) set_car_damage_ex = nullptr;
  decltype(&shift_render_trigger_collision_vfx) trigger_collision_vfx = nullptr;
  decltype(&shift_render_trigger_collision_vfx_ex) trigger_collision_vfx_ex = nullptr;
  decltype(&shift_render_trigger_world_vfx) trigger_world_vfx = nullptr;
  decltype(&shift_render_trim_caches) trim_caches = nullptr;
  decltype(&shift_render_submit_ui4_stream) submit_ui4_stream = nullptr;
  decltype(&shift_render_car_thumbnail_rgba) car_thumbnail_rgba = nullptr;
  decltype(&shift_fmv_open_file) fmv_open_file = nullptr;
  decltype(&shift_fmv_open_vfs) fmv_open_vfs = nullptr;
  decltype(&shift_fmv_close) fmv_close = nullptr;
  decltype(&shift_fmv_update) fmv_update = nullptr;
  decltype(&shift_fmv_read_audio_stereo) fmv_read_audio_stereo = nullptr;
  decltype(&shift_fmv_record_frame) fmv_record_frame = nullptr;
  decltype(&shift_render_set_session_recording) set_session_recording = nullptr;
  decltype(&shift_render_drain_missing_events) drain_missing_events = nullptr;

  bool Load() {
    if (handle) return true;
    std::vector<std::filesystem::path> candidates;
    const std::string cvar_dll = REXCVAR_GET(crimson_native_renderer_dll);
    if (!cvar_dll.empty()) candidates.emplace_back(cvar_dll);
    const std::filesystem::path exe_dir = rex::filesystem::GetExecutableFolder();
#if defined(_WIN32)
    candidates.push_back(exe_dir / "shift_forzatech_render.dll");
#else
    candidates.push_back(exe_dir / "libshift_forzatech_render.so");
#endif
#if defined(CRIMSON_SHIFT_FORZATECH_RENDER_DEFAULT_DLL)
    candidates.emplace_back(CRIMSON_SHIFT_FORZATECH_RENDER_DEFAULT_DLL);
#endif
    for (const auto& p : candidates) {
      std::error_code ec;
      if (p.empty() || !std::filesystem::is_regular_file(p, ec)) continue;
#if defined(_WIN32)
      handle = LoadLibraryW(p.wstring().c_str());
#else
      handle = dlopen(p.c_str(), RTLD_NOW | RTLD_LOCAL);
#endif
      if (handle) {
        REXLOG_INFO("Loaded ForzaTech Render ABI v{} DLL: {}", SHIFT_FORZATECH_RENDER_ABI_VERSION,
                    p.string());
        break;
      }
    }
    if (!handle) {
      REXLOG_ERROR("Failed to load shift_forzatech_render shared library");
      return false;
    }

    auto sym = [this](const char* name) -> void* {
#if defined(_WIN32)
      return reinterpret_cast<void*>(GetProcAddress(handle, name));
#else
      return dlsym(handle, name);
#endif
    };
    create = reinterpret_cast<decltype(create)>(sym("shift_render_create"));
    destroy = reinterpret_cast<decltype(destroy)>(sym("shift_render_destroy"));
    mount_content = reinterpret_cast<decltype(mount_content)>(sym("shift_render_mount_content"));
    set_world = reinterpret_cast<decltype(set_world)>(sym("shift_render_set_world"));
    prewarm_ex = reinterpret_cast<decltype(prewarm_ex)>(sym("shift_render_prewarm_ex"));
    prime_spawn = reinterpret_cast<decltype(prime_spawn)>(sym("shift_render_prime_spawn"));
    reset_auto_exposure =
        reinterpret_cast<decltype(reset_auto_exposure)>(sym("shift_render_reset_auto_exposure"));
    get_title_caps = reinterpret_cast<decltype(get_title_caps)>(sym("shift_render_get_title_caps"));
    record_frame = reinterpret_cast<decltype(record_frame)>(sym("shift_render_record_frame"));
    record_hud_overlay =
        reinterpret_cast<decltype(record_hud_overlay)>(sym("shift_render_record_hud_overlay"));
    set_graphics = reinterpret_cast<decltype(set_graphics)>(sym("shift_render_set_graphics"));
    set_quality = reinterpret_cast<decltype(set_quality)>(sym("shift_render_set_quality"));
    get_debug_stats =
        reinterpret_cast<decltype(get_debug_stats)>(sym("shift_render_get_debug_stats"));
    dump_frame_manifest =
        reinterpret_cast<decltype(dump_frame_manifest)>(sym("shift_render_dump_frame_manifest"));
    get_parity_summary =
        reinterpret_cast<decltype(get_parity_summary)>(sym("shift_render_get_parity_summary"));
    has_car_asset = reinterpret_cast<decltype(has_car_asset)>(sym("shift_render_has_car_asset"));
    prewarm_car = reinterpret_cast<decltype(prewarm_car)>(sym("shift_render_prewarm_car"));
    set_car_livery_blocks = reinterpret_cast<decltype(set_car_livery_blocks)>(
        sym("shift_render_set_car_livery_blocks"));
    set_car_livery_rgba =
        reinterpret_cast<decltype(set_car_livery_rgba)>(sym("shift_render_set_car_livery_rgba"));
    compose_car_livery =
        reinterpret_cast<decltype(compose_car_livery)>(sym("shift_render_compose_car_livery"));
    clear_car_livery =
        reinterpret_cast<decltype(clear_car_livery)>(sym("shift_render_clear_car_livery"));
    set_car_digital_gauge_blocks = reinterpret_cast<decltype(set_car_digital_gauge_blocks)>(
        sym("shift_render_set_car_digital_gauge_blocks"));
    set_car_digital_gauge_rgba = reinterpret_cast<decltype(set_car_digital_gauge_rgba)>(
        sym("shift_render_set_car_digital_gauge_rgba"));
    clear_car_digital_gauge = reinterpret_cast<decltype(clear_car_digital_gauge)>(
        sym("shift_render_clear_car_digital_gauge"));
    set_car_damage_ex =
        reinterpret_cast<decltype(set_car_damage_ex)>(sym("shift_render_set_car_damage_ex"));
    trigger_collision_vfx = reinterpret_cast<decltype(trigger_collision_vfx)>(
        sym("shift_render_trigger_collision_vfx"));
    trigger_collision_vfx_ex = reinterpret_cast<decltype(trigger_collision_vfx_ex)>(
        sym("shift_render_trigger_collision_vfx_ex"));
    trigger_world_vfx =
        reinterpret_cast<decltype(trigger_world_vfx)>(sym("shift_render_trigger_world_vfx"));
    trim_caches = reinterpret_cast<decltype(trim_caches)>(sym("shift_render_trim_caches"));
    submit_ui4_stream =
        reinterpret_cast<decltype(submit_ui4_stream)>(sym("shift_render_submit_ui4_stream"));
    car_thumbnail_rgba =
        reinterpret_cast<decltype(car_thumbnail_rgba)>(sym("shift_render_car_thumbnail_rgba"));
    fmv_open_file = reinterpret_cast<decltype(fmv_open_file)>(sym("shift_fmv_open_file"));
    fmv_open_vfs = reinterpret_cast<decltype(fmv_open_vfs)>(sym("shift_fmv_open_vfs"));
    fmv_close = reinterpret_cast<decltype(fmv_close)>(sym("shift_fmv_close"));
    fmv_update = reinterpret_cast<decltype(fmv_update)>(sym("shift_fmv_update"));
    fmv_read_audio_stereo =
        reinterpret_cast<decltype(fmv_read_audio_stereo)>(sym("shift_fmv_read_audio_stereo"));
    fmv_record_frame =
        reinterpret_cast<decltype(fmv_record_frame)>(sym("shift_fmv_record_frame"));
    set_session_recording = reinterpret_cast<decltype(set_session_recording)>(
        sym("shift_render_set_session_recording"));
    drain_missing_events = reinterpret_cast<decltype(drain_missing_events)>(
        sym("shift_render_drain_missing_events"));

    if (!create || !destroy || !mount_content || !record_frame) {
      REXLOG_ERROR("shift_forzatech_render missing required ABI v26 entry points");
      Unload();
      return false;
    }
    return true;
  }

  void Unload() {
    if (!handle) return;
#if defined(_WIN32)
    FreeLibrary(handle);
#else
    dlclose(handle);
#endif
    handle = nullptr;
    create = nullptr;
    destroy = nullptr;
    mount_content = nullptr;
    set_world = nullptr;
    prewarm_ex = nullptr;
    reset_auto_exposure = nullptr;
    get_title_caps = nullptr;
    record_frame = nullptr;
    record_hud_overlay = nullptr;
    set_graphics = nullptr;
    set_quality = nullptr;
    get_debug_stats = nullptr;
    dump_frame_manifest = nullptr;
    get_parity_summary = nullptr;
    has_car_asset = nullptr;
    prewarm_car = nullptr;
    set_car_livery_blocks = nullptr;
    set_car_livery_rgba = nullptr;
    compose_car_livery = nullptr;
    clear_car_livery = nullptr;
    set_car_digital_gauge_blocks = nullptr;
    set_car_digital_gauge_rgba = nullptr;
    clear_car_digital_gauge = nullptr;
    set_car_damage_ex = nullptr;
    submit_ui4_stream = nullptr;
    car_thumbnail_rgba = nullptr;
    fmv_open_file = nullptr;
    fmv_open_vfs = nullptr;
    fmv_close = nullptr;
    fmv_update = nullptr;
    fmv_read_audio_stereo = nullptr;
    fmv_record_frame = nullptr;
    set_session_recording = nullptr;
    drain_missing_events = nullptr;
  }
};

struct VkColorTarget {
  VkImage image = VK_NULL_HANDLE;
  VkDeviceMemory memory = VK_NULL_HANDLE;
  VkImageView view = VK_NULL_HANDLE;
  VkFormat format = VK_FORMAT_UNDEFINED;
  uint32_t width = 0u;
  uint32_t height = 0u;
};

struct SceneSnapshot {
  uint64_t seq = 0u;
  uint64_t track_gen = 0u;
  uint32_t track_id = 0u;
  uint32_t tod_index = 0u;
  uint32_t game_mode = 0u;
  uint32_t camera_mode = 0u;
  uint32_t frame_flags = 0u;
  bool valid_3d = false;
  bool is_paused = false;
  bool is_rewinding = false;
  bool is_showroom = false;
  bool race_started = false;
  float time_of_day_sec = 43200.0f;
  float real_time_sec = 0.0f;
  float dt_sec = 1.0f / 60.0f;
  float near_plane = 0.25f;
  float far_plane = 20000.0f;
  float fov_y = 1.0472f;
  float proj00 = 1.0f;
  float proj11 = -1.0f;
  double view_proj_d[16]{};
  double eye_d[3]{};
  float guest_view[16]{};
  float guest_proj[16]{};
  bool has_guest_vp = false;
  std::string world_spec;
  ShiftAuthLightingState auth_lighting{};
  float auth_c222_sky_scale[4]{};
  float auth_c223_road_spec[4]{};
  float auth_c247_dark_color[4]{};
  float auth_track_lightmap_params[4]{};
  bool auth_has_extended = false;
  uint32_t pvs_total_instances = 0u;
  uint32_t pvs_visible_instances = 0u;
  uint32_t pvs_disturbed_coll_objs = 0u;
  std::array<int32_t, fm4_world_oids::kTrackMaxActivePvsZones> pvs_active_zones{-1, -1, -1,
                                                                                -1, -1, -1};
  std::vector<uint32_t> hidden_world_oids;
  uint64_t hidden_world_oids_hash = 0u;
  std::vector<ShiftSmashableBodyState> smashable_bodies;
  bool guest_smashables_authoritative = false;
  std::vector<ShiftDrivingLineVertex> driving_line_vertices;
  // M4: Live guest race/showroom cars, Autovista *_SLOD bones, mirror & gauge/livery/damage.
  bool rearview_mirror_enabled = false;
  float mirror_vp[16]{};
  float mirror_eye[3]{};
  std::vector<ShiftCarState> cars;
  std::vector<fm4_cars::Fm4ExtractedCar> extracted_cars;
  std::vector<ShiftAnimBone32> anim_bones;
  // M5: Live guest particles, crowds, animated pgeo models, and skidmarks.
  std::vector<ShiftCrowdSpectatorState> crowd_spectators;
  uint64_t crowd_layout_hash = 0u;
  std::vector<ShiftSkidQuadState> skid_quads;
  uint64_t skid_layout_hash = 0u;
  std::vector<ShiftParticleEmitterState> particle_emitters;
  std::vector<ShiftParticleState> particles;
  uint64_t particle_layout_hash = 0u;
  std::vector<ShiftAnimatedObjectState> animated_objects;
  // M6: Stage 4 retail 947_HUD, scoring, dynamic laps, countdown, Rivals/Bowling/Autocross.
  bool pure_driving_stage4 = false;
  bool hud_screen_active = false;
  ShiftDrivingHudState hud{};
  ShiftCircuitHudExt circuit_hud_ext{};
  std::vector<ShiftMinimapBlip> hud_blips;
};

// Shared M2/M3/M4/M5 observed guest state (written by read-only TU4 observer hooks).
std::mutex g_obs_mutex;
std::string g_observed_track = "HomeSpace07";
std::string g_observed_ribbon = "ribbon_00";
uint32_t g_observed_tod_index = 0u;
uint64_t g_observed_track_gen = 1u;
// Track/session observation state (g_vdswap_seq declared near top for page-cache keying).
std::atomic<uint32_t> g_race_session_addr{0u};
std::atomic<uint32_t> g_active_track_addr{0u};
std::atomic<uint64_t> g_sim_step_seq{0u};
std::atomic<uint64_t> g_livery_bake_gen{1u};

Fm4AuthLightingStore g_auth_lighting_store{};
fm4_world_oids::Fm4WorldOidsStore g_world_oids_store{};
CoherentPoseRing<CoherentSimPoseSnapshot> g_pose_ring{};
fm4_cars::Fm4PresentationCarRegistry g_pres_car_registry{};
fm4_vfx::Fm4VfxRegistry g_vfx_registry{};

inline uint64_t SteadyNowNs() {
  return uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(
                      std::chrono::steady_clock::now().time_since_epoch())
                      .count());
}

// Builds Vulkan reversed-Z rear-facing mirror VP from player chassis basis using
// FM4's verified CMirrorRenderer (0x828D9BA8) frustum: fovY=15 deg, aspect=4.5, zn=0.2, zf=5000.
void BuildFm4RearviewMirrorVp(const float rx[3], const float ry[3], const float rz[3],
                              const double car_pos[3], float out_vp[16], float out_eye[3]) {
  const double ex = car_pos[0] + ry[0] * 1.08 + rz[0] * 0.25;
  const double ey = car_pos[1] + ry[1] * 1.08 + rz[1] * 0.25;
  const double ez = car_pos[2] + ry[2] * 1.08 + rz[2] * 0.25;
  out_eye[0] = float(ex);
  out_eye[1] = float(ey);
  out_eye[2] = float(ez);
  const double r[3] = {-rx[0], -rx[1], -rx[2]};
  const double f[3] = {-rz[0], -rz[1], -rz[2]};
  const double u[3] = {ry[0], ry[1], ry[2]};
  double view[16]{};
  view[0] = r[0]; view[4] = r[1]; view[8] = r[2];
  view[12] = -(r[0] * ex + r[1] * ey + r[2] * ez);
  view[1] = u[0]; view[5] = u[1]; view[9] = u[2];
  view[13] = -(u[0] * ex + u[1] * ey + u[2] * ez);
  view[2] = -f[0]; view[6] = -f[1]; view[10] = -f[2];
  view[14] = (f[0] * ex + f[1] * ey + f[2] * ez);
  view[15] = 1.0;
  const double zn = 0.20, zf = 5000.0;
  const double fy = 7.595754112725150;   // 1 / tan(7.5 deg)
  const double fx = fy / 4.5;            // 1.687945358383367
  double proj[16]{};
  proj[0] = fx;
  proj[5] = -fy;
  proj[10] = zn / (zf - zn);
  proj[11] = -1.0;
  proj[14] = (zf * zn) / (zf - zn);
  for (int c = 0; c < 4; ++c) {
    for (int row = 0; row < 4; ++row) {
      out_vp[c * 4 + row] = float(proj[0 * 4 + row] * view[c * 4 + 0] +
                                  proj[1 * 4 + row] * view[c * 4 + 1] +
                                  proj[2 * 4 + row] * view[c * 4 + 2] +
                                  proj[3 * 4 + row] * view[c * 4 + 3]);
    }
  }
}

void QuatToBasisRows(const float q[4], float rx[3], float ry[3], float rz[3]) {
  const float x = q[0], y = q[1], z = q[2], w = q[3];
  const float xx = x * x, yy = y * y, zz = z * z;
  const float xy = x * y, xz = x * z, yz = y * z;
  const float wx = w * x, wy = w * y, wz = w * z;
  rx[0] = 1.0f - 2.0f * (yy + zz);
  rx[1] = 2.0f * (xy + wz);
  rx[2] = 2.0f * (xz - wy);
  ry[0] = 2.0f * (xy - wz);
  ry[1] = 1.0f - 2.0f * (xx + zz);
  ry[2] = 2.0f * (yz + wx);
  rz[0] = 2.0f * (xz + wy);
  rz[1] = 2.0f * (yz - wx);
  rz[2] = 1.0f - 2.0f * (xx + yy);
}

struct ObservedCameraState {
  std::mutex mtx;
  float view_mat[16]{};
  float proj_mat[16]{};
  uint64_t frame_stamp = 0u;
  bool valid = false;
  std::unordered_map<uint32_t, std::array<float, 16>> latched_car_pres_mats;
  uint64_t latched_car_stamp = 0u;
  bool latched_cockpit_active = false;
  uint32_t latched_cam_vtbl = 0u;
  uint64_t latched_cam_deactivate_seq = 0u;
  float mirror_view_mat[16]{};
  float mirror_proj_mat[16]{};
  uint64_t mirror_stamp = 0u;
  bool mirror_valid = false;
};
ObservedCameraState g_obs_cam{};

// Live render-thread car world transforms captured directly from
// CCarPresentation_Unified::SetWorldTransform (sub_823779A8, vt[8], 100% virtual).
// Snapshotted atomically into g_obs_cam.latched_car_pres_mats alongside v_guest!
std::mutex g_rt_car_mats_mtx;
std::unordered_map<uint32_t, std::array<float, 16>> g_rt_car_world_mats;

// Guest-authoritative active driving camera vtable (verified TU4 sub_82378C20 / sub_82682278).
std::atomic<bool> g_guest_cockpit_cam_active{false};
std::atomic<uint32_t> g_guest_active_cam_vtbl{0u};
std::atomic<uint64_t> g_guest_cam_update_seq{0u};
std::atomic<uint64_t> g_guest_cam_deactivate_seq{0u};

struct PoseTraceSample {
  uint64_t frame = 0u;
  std::string car;
  double car_pos[3]{};
  double cam_eye[3]{};
  float speed_kmh = 0.0f;
  uint8_t cockpit = 0u;
  bool camera_switch = false;
  uint32_t cam_vtbl = 0u;
};

struct PoseTraceRecorder {
  std::mutex mtx;
  std::vector<PoseTraceSample> samples;
  uint64_t last_seen_deactivate_seq = 0u;
  uint32_t last_cam_vtbl = 0u;
  uint64_t last_cam_stamp = 0u;
  uint32_t cam_switch_grace_stamps = 0u;
  double last_rel_pos[3]{};
  bool has_last_rel_pos = false;

  void RecordAndMaybeFlush(const PoseTraceSample& s, const std::string& path_str) {
    if (path_str.empty()) return;
    std::lock_guard<std::mutex> lock(mtx);
    if (samples.size() < 4096u) {
      samples.push_back(s);
    }
    if ((samples.size() % 300u) == 0u) {
      FlushLocked(path_str);
    }
  }

  void Flush(const std::string& path_str) {
    if (path_str.empty()) return;
    std::lock_guard<std::mutex> lock(mtx);
    if (!samples.empty()) FlushLocked(path_str);
  }

  void FlushLocked(const std::string& path_str) const {
    std::error_code ec;
    const std::filesystem::path p(path_str);
    if (p.has_parent_path()) std::filesystem::create_directories(p.parent_path(), ec);
    std::ofstream f(p, std::ios::out | std::ios::trunc);
    if (!f) return;
    f << "{\"samples\":[\n";
    for (size_t i = 0; i < samples.size(); ++i) {
      const auto& s = samples[i];
      char buf[512];
      std::snprintf(
          buf, sizeof(buf),
          "  {\"frame\":%llu,\"car\":\"%s\",\"car_pos\":[%.5f,%.5f,%.5f],"
          "\"cam_eye\":[%.5f,%.5f,%.5f],\"speed_kmh\":%.2f,\"cockpit\":%u,"
          "\"camera_switch\":%s,\"cam_vtbl\":\"0x%08X\"}%s\n",
          static_cast<unsigned long long>(s.frame), s.car.c_str(), s.car_pos[0], s.car_pos[1],
          s.car_pos[2], s.cam_eye[0], s.cam_eye[1], s.cam_eye[2], s.speed_kmh,
          static_cast<unsigned>(s.cockpit), s.camera_switch ? "true" : "false", s.cam_vtbl,
          (i + 1u < samples.size()) ? "," : "");
      f << buf;
    }
    f << "]}\n";
  }
};
PoseTraceRecorder g_pose_trace{};

// Track whether the current thread is inside a main-camera CTrackPresentation::Render pass.
thread_local uint32_t g_tl_main_track_addr = 0u;
thread_local uint32_t g_tl_main_tod_index = 0u;
thread_local bool g_tl_main_camera_pass = false;

std::string FormatRibbonName(uint32_t ribbon_index) {
  char buf[32];
  std::snprintf(buf, sizeof(buf), "ribbon_%02u", ribbon_index);
  return std::string(buf);
}

bool IsHomespaceTrackName(std::string_view name) {
  return name.find("HomeSpace") != std::string_view::npos ||
         name.find("Homespace") != std::string_view::npos ||
         name.find("homespace") != std::string_view::npos ||
         name.find("AutoVista") != std::string_view::npos ||
         name.find("Autovista") != std::string_view::npos ||
         name.find("Showroom") != std::string_view::npos;
}

class BridgeImpl {
 public:
  static constexpr size_t kRingSize = 8u;
  static constexpr size_t kTargetCount = 3u;

  struct RecordPayload {
    BridgeImpl* self = nullptr;
    VkColorTarget target{};
    VkColorTarget hud_target{};
    SceneSnapshot snap{};
    bool camera_cut = false;
    bool exposure_reset = false;
    bool draw_native_hud = false;
    bool separate_hud_overlay = false;
    bool allow_2d_ui4_only = false;
    bool ui4_owns_hud = false;
    bool ui4_lockstep_exact = false;
    bool is_fmv = false;
    bool want_motion = false;
    uint64_t ui4_frame_seq = 0u;
    uint32_t compare_mode = 0u;
    float jitter_x = 0.0f;
    float jitter_y = 0.0f;
  };

  void Install(rex::system::IGraphicsSystem* gs, const MountConfig& mount) {
    std::lock_guard lock(lifecycle_mutex_);
    shutting_down_.store(false, std::memory_order_release);
    graphics_system_ = gs;
    mount_ = mount;
    installed_ = true;

    if (gs) {
      rex::system::NativeSceneBridge bridge{};
      bridge.user = this;
      bridge.on_device_ready = &OnDeviceReadyThunk;
      bridge.on_device_shutdown = &OnDeviceShutdownThunk;
      bridge.on_prepare_swap = &OnPrepareSwapThunk;
      bridge.on_finish_swap = &OnFinishSwapThunk;
      gs->SetNativeSceneBridge(&bridge);
    }

    const std::string mode = REXCVAR_GET(crimson_native_renderer);
    const uint32_t bypass_stage = REXCVAR_GET(crimson_native_renderer_bypass_stage);
    const uint32_t cfg_cmp = REXCVAR_GET(crimson_native_renderer_compare);
    const bool stage5_boot = (mode == "native") && (bypass_stage >= 5u) && (cfg_cmp == 0u) &&
                             !IsParityBundleConfigured();
    ui4_bridge::Ui4PassiveBridge::Instance().SetNativeExecutorReady(stage5_boot);
    if (stage5_boot) {
      last_readback_exempt_ = 0;
      readback_exempt_active_.store(false, std::memory_order_release);
      rex::cvar::SetFlagByName("fh1_readback_resolve_sizes", "");
      rex::cvar::SetFlagByName("fh1_readback_enclosing_sizes", "");
      SetBypassState(true, true);
    }
    const bool scene_cull = crimson::guest_native::IsSceneCullEnabled();
    REXLOG_INFO(
        "ForzaTech FM4 render bridge installed (ABI v{}, title=SHIFT_TITLE_FM4, mode={}, "
        "stage={}, scene_cull={}, game_root={}, tu={}, disc2={})",
        SHIFT_FORZATECH_RENDER_ABI_VERSION, mode, REXCVAR_GET(crimson_native_renderer_bypass_stage),
        scene_cull ? "true" : "false", mount.game_root.string(),
        ResolveFm4TuPath(mount.tu_path).string(), ResolveFm4Disc2Path(mount.disc2_path).string());
    diagnostics::RecordEvent(
        "forzatech_bridge.installed",
        {{"abi_version", std::to_string(SHIFT_FORZATECH_RENDER_ABI_VERSION)},
         {"title_id", "SHIFT_TITLE_FM4"},
         {"mode", mode},
         {"bypass_stage", std::to_string(REXCVAR_GET(crimson_native_renderer_bypass_stage))},
         {"scene_cull", scene_cull ? "true" : "false"},
         {"game_root", mount.game_root.string()}});
  }

  void Uninstall(rex::system::IGraphicsSystem* gs) {
    std::lock_guard lock(lifecycle_mutex_);
    shutting_down_.store(true, std::memory_order_release);
    SetBypassState(false, false);
    if (gs) {
      gs->SetNativeFullBypassActive(false);
      gs->SetNative3dBypassActive(false);
      gs->SetNativeSceneBridge(nullptr);
    }
    OnDeviceShutdown();
    g_pose_trace.Flush(REXCVAR_GET(crimson_native_pose_trace_path));
    graphics_system_ = nullptr;
    installed_ = false;
  }

  void PublishCurrentSceneSnapshot(uint64_t seq) {
    const uint64_t cap_start_ns = SteadyNowNs();
    SceneSnapshot snap{};
    snap.seq = seq;

    float v_guest[16]{}, p_guest[16]{};
    bool cam_valid = false;
    uint64_t cam_frame_stamp = 0u;
    bool latched_cockpit_active = false;
    uint32_t latched_cam_vtbl = 0u;
    uint64_t latched_cam_deactivate_seq = 0u;
    std::unordered_map<uint32_t, std::array<float, 16>> latched_car_mats;
    {
      std::lock_guard clk(g_obs_cam.mtx);
      if (g_obs_cam.valid && (seq <= g_obs_cam.frame_stamp + 8u)) {
        std::memcpy(v_guest, g_obs_cam.view_mat, sizeof(v_guest));
        std::memcpy(p_guest, g_obs_cam.proj_mat, sizeof(p_guest));
        cam_valid = true;
        cam_frame_stamp = g_obs_cam.frame_stamp;
        latched_cockpit_active = g_obs_cam.latched_cockpit_active;
        latched_cam_vtbl = g_obs_cam.latched_cam_vtbl;
        latched_cam_deactivate_seq = g_obs_cam.latched_cam_deactivate_seq;
        if (g_obs_cam.latched_car_stamp == g_obs_cam.frame_stamp &&
            !g_obs_cam.latched_car_pres_mats.empty()) {
          latched_car_mats = g_obs_cam.latched_car_pres_mats;
        }
      }
    }

    std::string track, ribbon;
    uint64_t track_gen = 0u;
    uint32_t tod_idx = 0u;
    {
      std::lock_guard olk(g_obs_mutex);
      track = g_observed_track;
      ribbon = g_observed_ribbon;
      track_gen = g_observed_track_gen;
      tod_idx = g_observed_tod_index;
    }

    snap.track_gen = track_gen;
    snap.tod_index = tod_idx;
    snap.is_showroom = IsHomespaceTrackName(track);
    snap.world_spec = ribbon.empty() ? track : (track + "/" + ribbon);
    snap.is_paused = pause_menu_open_.load(std::memory_order_relaxed);
    snap.game_mode = game_mode_.load(std::memory_order_relaxed);

    const auto now = std::chrono::steady_clock::now();
    if (!has_clock_) {
      start_time_ = now;
      last_time_ = now;
      has_clock_ = true;
    }
    snap.real_time_sec = std::chrono::duration<float>(now - start_time_).count();
    snap.dt_sec =
        std::clamp(std::chrono::duration<float>(now - last_time_).count(), 0.001f, 0.1f);
    last_time_ = now;

    if (cam_valid) {
      std::memcpy(snap.guest_view, v_guest, sizeof(snap.guest_view));
      std::memcpy(snap.guest_proj, p_guest, sizeof(snap.guest_proj));
      snap.has_guest_vp = true;
      const bool neg_z = REXCVAR_GET(crimson_native_negate_world_z);
      snap.valid_3d = BuildVulkanVpFromGuestView(v_guest, p_guest, neg_z, snap.view_proj_d,
                                                 snap.eye_d, snap.fov_y, snap.near_plane,
                                                 snap.far_plane, snap.proj00, snap.proj11);
    }

    // M2: Guest-authoritative FM4 lighting + L1 SH + discrete Multi-TOD.
    Fm4ObservedAuthLighting auth_l{};
    if (g_auth_lighting_store.QueryFresh(track_gen, seq, 8u, auth_l)) {
      snap.auth_lighting = auth_l.state;
      std::memcpy(snap.auth_c222_sky_scale, auth_l.c222_sky_scale,
                  sizeof(snap.auth_c222_sky_scale));
      std::memcpy(snap.auth_c223_road_spec, auth_l.c223_road_spec1,
                  sizeof(snap.auth_c223_road_spec));
      std::memcpy(snap.auth_c247_dark_color, auth_l.c247_dark_color,
                  sizeof(snap.auth_c247_dark_color));
      std::memcpy(snap.auth_track_lightmap_params, auth_l.state.track_lightmap_params,
                  sizeof(snap.auth_track_lightmap_params));
      snap.auth_has_extended = true;
      snap.tod_index = auth_l.tod_index;
      snap.frame_flags |= SHIFT_FRAME_FLAG_AUTH_LIGHTING;
    }

    // M3: Guest-authoritative FPVS 0x1B/.pvspatch PVS + smashable OIDs + driving line.
    fm4_world_oids::Fm4MergedWorldOids merged_oids{};
    if (g_world_oids_store.BuildMergedSnapshot(track_gen, ribbon, seq, 8u, merged_oids)) {
      snap.pvs_total_instances = merged_oids.pvs_total_oids;
      snap.pvs_visible_instances = merged_oids.pvs_visible_oids;
      snap.pvs_disturbed_coll_objs = merged_oids.disturbed_coll_objs;
      snap.pvs_active_zones = merged_oids.active_zones;
      snap.hidden_world_oids = std::move(merged_oids.hidden_oids);
      snap.hidden_world_oids_hash = merged_oids.hidden_oids_hash;
      snap.smashable_bodies = std::move(merged_oids.smashable_bodies);
      snap.guest_smashables_authoritative = merged_oids.has_coll_objs;
      snap.driving_line_vertices = std::move(merged_oids.driving_line_vertices);
    if (merged_oids.has_pvs || merged_oids.has_coll_objs) {
        snap.frame_flags |= SHIFT_FRAME_FLAG_AUTH_WORLD_OIDS;
      }
    }

    // M4: Guest-authoritative 12/16-car race grids (360 Hz CoherentPoseRing) OR
    // Homespace / Autovista *_SLOD cars + articulated bones + gauges + liveries + mirror.
    auto* ks = rex::system::kernel_state();
    auto* mem = ks ? ks->memory() : nullptr;
    if (mem) {
      auto rd_u32 = [mem](uint32_t a, uint32_t& v) { return SafeReadGuestU32(mem, a, v); };
      auto rd_u8 = [mem](uint32_t a, uint8_t& v) { return SafeReadGuestU8(mem, a, v); };
      auto rd_f32 = [mem](uint32_t a, float& v) { return SafeReadGuestF32(mem, a, v); };
      const bool neg_z = REXCVAR_GET(crimson_native_negate_world_z);
      uint32_t race_sess = fm4_cars::ResolveFm4RaceSession(rd_u32);
      if (!race_sess) race_sess = g_race_session_addr.load(std::memory_order_acquire);

      if (race_sess != 0u) {
        uint8_t sess_paused = 0u;
        if (SafeReadGuestU8(mem, race_sess + fm4_cars::kRaceSessionPausedU8Ofs, sess_paused) &&
            sess_paused != 0u) {
          snap.is_paused = true;
        }
        // Read race car transforms from the 60 Hz presentation-latched CCarPresentation_Unified+912
        // matrices captured atomically alongside v_guest in ObserveTrackRenderEntry (eliminates
        // car-only CoherentPoseRing -4 ms desync & 360 Hz physics/camera timestamp jitter!).
        (void)fm4_cars::ExtractFm4RaceCars(
            race_sess, rd_u32, rd_u8, rd_f32, neg_z, snap.extracted_cars, nullptr,
            latched_car_mats.empty() ? nullptr : &latched_car_mats);
        for (auto& ec : snap.extracted_cars) {
          if (ec.pres_addr) {
            g_pres_car_registry.AttachBones(ec.pres_addr, ec.state, snap.anim_bones);
          }
        }
      }
      if (snap.extracted_cars.empty()) {
        const bool force_slod = (track.find("AutoVista") != std::string::npos ||
                                 track.find("Autovista") != std::string::npos ||
                                 track.find("Homespace03") != std::string::npos ||
                                 track.find("HomeSpace03") != std::string::npos);
        fm4_cars::ExtractFm4ShowroomCars(g_pres_car_registry, rd_u32, rd_u8, rd_f32, neg_z,
                                         force_slod, snap.extracted_cars, snap.anim_bones);
      }

      bool any_gauge = false;
      const bool guest_cockpit_active =
          cam_valid ? latched_cockpit_active
                    : g_guest_cockpit_cam_active.load(std::memory_order_acquire);
      snap.cars.reserve(snap.extracted_cars.size());
      for (size_t i = 0; i < snap.extracted_cars.size(); ++i) {
        auto& ec = snap.extracted_cars[i];
        if (ec.gauge_tex.valid) any_gauge = true;
        if (!snap.is_showroom && snap.valid_3d && (ec.state.is_player != 0u || i == 0u) &&
            guest_cockpit_active) {
          float rx[3]{}, ry[3]{}, rz[3]{};
          QuatToBasisRows(ec.state.orientation_quat, rx, ry, rz);
          ec.state.is_cockpit_view = 1u;
          snap.rearview_mirror_enabled = true;
          bool used_guest_mirror = false;
          float mv[16]{}, mp[16]{};
          {
            std::lock_guard clk(g_obs_cam.mtx);
            if (g_obs_cam.mirror_valid && seq <= g_obs_cam.mirror_stamp + 8u) {
              std::memcpy(mv, g_obs_cam.mirror_view_mat, sizeof(mv));
              std::memcpy(mp, g_obs_cam.mirror_proj_mat, sizeof(mp));
              used_guest_mirror = true;
            }
          }
          if (used_guest_mirror) {
            double mvp_d[16]{}, meye_d[3]{};
            float mfov = 0.0f, mzn = 0.2f, mzf = 5000.0f, mp0 = 0.0f, mp1 = 0.0f;
            if (BuildVulkanVpFromGuestView(mv, mp, neg_z, mvp_d, meye_d, mfov, mzn, mzf, mp0,
                                           mp1)) {
              for (int k = 0; k < 16; ++k) snap.mirror_vp[k] = float(mvp_d[k]);
              for (int k = 0; k < 3; ++k) snap.mirror_eye[k] = float(meye_d[k]);
            } else {
              used_guest_mirror = false;
            }
          }
          if (!used_guest_mirror) {
            BuildFm4RearviewMirrorVp(rx, ry, rz, ec.state.position, snap.mirror_vp,
                                     snap.mirror_eye);
          }
        }
        snap.cars.push_back(ec.state);
      }
      if (!snap.cars.empty() && snap.cars[0].media_name[0] != '\0') {
        std::lock_guard plk(player_car_mutex_);
        last_player_car_id_ = snap.cars[0].car_id;
        last_player_car_sid_ = snap.cars[0].stable_id;
        last_player_car_media_ = snap.cars[0].media_name;
      }
      if (!snap.is_showroom && snap.valid_3d && !snap.cars.empty()) {
        const std::string trace_path = REXCVAR_GET(crimson_native_pose_trace_path);
        if (!trace_path.empty()) {
          const uint32_t cur_vtbl =
              cam_valid ? latched_cam_vtbl : g_guest_active_cam_vtbl.load(std::memory_order_relaxed);
          const uint64_t deact_seq =
              cam_valid ? latched_cam_deactivate_seq
                        : g_guest_cam_deactivate_seq.load(std::memory_order_acquire);
          bool cam_sw = false;
          if (deact_seq != g_pose_trace.last_seen_deactivate_seq) {
            g_pose_trace.last_seen_deactivate_seq = deact_seq;
            g_pose_trace.cam_switch_grace_stamps = 2u;
            cam_sw = true;
          }
          if (cur_vtbl != 0u && g_pose_trace.last_cam_vtbl != 0u &&
              cur_vtbl != g_pose_trace.last_cam_vtbl) {
            g_pose_trace.cam_switch_grace_stamps = 2u;
            cam_sw = true;
          }
          if (cur_vtbl != 0u) g_pose_trace.last_cam_vtbl = cur_vtbl;
          const double rel_now[3] = {
              snap.cars[0].position[0] - snap.eye_d[0],
              snap.cars[0].position[1] - snap.eye_d[1],
              snap.cars[0].position[2] - snap.eye_d[2],
          };
          if (g_pose_trace.cam_switch_grace_stamps > 0u) {
            if (g_pose_trace.has_last_rel_pos) {
              const double dx = rel_now[0] - g_pose_trace.last_rel_pos[0];
              const double dy = rel_now[1] - g_pose_trace.last_rel_pos[1];
              const double dz = rel_now[2] - g_pose_trace.last_rel_pos[2];
              if (std::sqrt(dx * dx + dy * dy + dz * dz) > 0.25) {
                cam_sw = true;
                g_pose_trace.cam_switch_grace_stamps = 0u;
              }
            }
            if (cam_frame_stamp != g_pose_trace.last_cam_stamp &&
                g_pose_trace.cam_switch_grace_stamps > 0u) {
              --g_pose_trace.cam_switch_grace_stamps;
            }
          }
          g_pose_trace.last_cam_stamp = cam_frame_stamp;
          std::memcpy(g_pose_trace.last_rel_pos, rel_now, sizeof(rel_now));
          g_pose_trace.has_last_rel_pos = true;
          PoseTraceSample ps{};
          ps.frame = seq;
          ps.car = snap.cars[0].media_name[0] ? snap.cars[0].media_name : "unknown";
          ps.car_pos[0] = snap.cars[0].position[0];
          ps.car_pos[1] = snap.cars[0].position[1];
          ps.car_pos[2] = snap.cars[0].position[2];
          ps.cam_eye[0] = snap.eye_d[0];
          ps.cam_eye[1] = snap.eye_d[1];
          ps.cam_eye[2] = snap.eye_d[2];
          ps.speed_kmh = snap.cars[0].speed_mps * 3.6f;
          ps.cockpit = snap.cars[0].is_cockpit_view;
          ps.camera_switch = cam_sw;
          ps.cam_vtbl = cur_vtbl;
          g_pose_trace.RecordAndMaybeFlush(ps, trace_path);
        }
      }
      if (any_gauge) {
        snap.frame_flags |= SHIFT_FRAME_FLAG_AUTH_DIGITAL_GAUGES;
      }

      // M5: Guest-authoritative Skidmarks, Particles, Crowds, and Animated Models.
      // Strict NC6 lifecycle hygiene: showroom / menu clears all track VFX cleanly.
      if (snap.is_showroom) {
        snap.frame_flags |= SHIFT_FRAME_FLAG_AUTH_SKIDMARKS | SHIFT_FRAME_FLAG_AUTH_PARTICLES |
                            SHIFT_FRAME_FLAG_AUTH_CROWDS | SHIFT_FRAME_FLAG_AUTH_ANIM_PGEO;
      } else if (snap.valid_3d) {
        auto rd_u16 = [mem](uint32_t a, uint16_t& v) { return SafeReadGuestU16(mem, a, v); };
        // Cached + direct-mapped fast path for CSkidMarks (avoids 112k SafeReadGuest calls/frame
        // = 25-38 ms/frame stall on the GPU submission worker when 4,000 skid quads are active!).
        {
          uint32_t svtbl = 0u, svb = 0u, sib = 0u, sused = 0u, sr = 0u, sw = 0u;
          if (SafeReadGuestU32(mem, fm4_vfx::kSkidMarksSingletonAddr, svtbl) &&
              svtbl == fm4_vfx::kSkidMarksVtable &&
              SafeReadGuestU32(mem, fm4_vfx::kSkidMarksSingletonAddr + fm4_vfx::kSkidVbPtrOfs, svb) &&
              SafeReadGuestU32(mem, fm4_vfx::kSkidMarksSingletonAddr + fm4_vfx::kSkidIbPtrOfs, sib) &&
              SafeReadGuestU32(mem, fm4_vfx::kSkidMarksSingletonAddr + fm4_vfx::kSkidUsedQuadsOfs, sused) &&
              SafeReadGuestU32(mem, fm4_vfx::kSkidMarksSingletonAddr + fm4_vfx::kSkidIbReadOfs, sr) &&
              SafeReadGuestU32(mem, fm4_vfx::kSkidMarksSingletonAddr + fm4_vfx::kSkidIbWriteOfs, sw) &&
              svb && sib) {
            const uint64_t skid_now_ns = SteadyNowNs();
            const bool gen_changed = !skid_cache_valid_ || skid_cache_gen_ != track_gen ||
                                     skid_cache_neg_z_ != neg_z;
            const bool header_same =
                !gen_changed && skid_cache_vb_ == svb && skid_cache_ib_ == sib &&
                skid_cache_used_ == sused && skid_cache_read_ == sr && skid_cache_write_ == sw;
            // Throttle active tire-spin ring updates to ~20 Hz (50 ms) so shift-engine does not
            // rebuild 24,000 skid vertices at 180 Hz; always refresh immediately on track change
            // or clear (sused == 0). Also guard against sr == sw wraparound tear when sused > 0.
            const bool throttled = !gen_changed && sused > 0u && !skid_cache_quads_.empty() &&
                                   (skid_now_ns - skid_cache_last_ns_) < 50'000'000ull;
            if (!header_same && !throttled) {
              std::vector<ShiftSkidQuadState> new_quads;
              new_quads.reserve(std::min<size_t>(sused, fm4_vfx::kSkidMaxOutputQuads));
              uint64_t new_hash = 0u;
              const uint32_t vb_page0 = svb >> 12;
              const uint32_t vb_page_end = (svb + fm4_vfx::kSkidMaxVbVerts * fm4_vfx::kSkidVbStride - 1u) >> 12;
              const uint32_t ib_page0 = sib >> 12;
              const uint32_t ib_page_end = (sib + fm4_vfx::kSkidMaxIbIndices * 2u - 1u) >> 12;
              const uint32_t vb_npages = (vb_page_end >= vb_page0) ? (vb_page_end - vb_page0 + 1u) : 0u;
              const uint32_t ib_npages = (ib_page_end >= ib_page0) ? (ib_page_end - ib_page0 + 1u) : 0u;
              if (sused > 0u && sr <= fm4_vfx::kSkidMaxIbIndices &&
                  sw <= fm4_vfx::kSkidMaxIbIndices && (sr & 3u) == 0u && (sw & 3u) == 0u &&
                  vb_npages > 0u && vb_npages <= 96u && ib_npages > 0u && ib_npages <= 16u) {
                bool vb_pg[96]{};
                bool ib_pg[16]{};
                for (uint32_t pi = 0u; pi < vb_npages; ++pi) {
                  vb_pg[pi] = GuestPageReadableCached(mem, vb_page0 + pi);
                }
                for (uint32_t pi = 0u; pi < ib_npages; ++pi) {
                  ib_pg[pi] = GuestPageReadableCached(mem, ib_page0 + pi);
                }
                auto ib_ok = [&](uint32_t byte_ofs) -> bool {
                  const uint32_t a0 = sib + byte_ofs;
                  const uint32_t a1 = a0 + 1u;
                  return ib_pg[(a0 >> 12) - ib_page0] && ib_pg[(a1 >> 12) - ib_page0];
                };
                auto vb_ok = [&](uint32_t byte_ofs) -> bool {
                  const uint32_t a0 = svb + byte_ofs;
                  const uint32_t a1 = a0 + fm4_vfx::kSkidVbStride - 1u;
                  return vb_pg[(a0 >> 12) - vb_page0] && vb_pg[(a1 >> 12) - vb_page0];
                };
                const auto* vb_raw = mem->TranslateVirtual<const uint8_t*>(svb);
                const auto* ib_raw = mem->TranslateVirtual<const uint8_t*>(sib);
                auto fast_u16 = [ib_raw](uint32_t byte_ofs) -> uint16_t {
                  return uint16_t((uint16_t(ib_raw[byte_ofs]) << 8u) | ib_raw[byte_ofs + 1u]);
                };
                auto fast_u32 = [vb_raw](uint32_t byte_ofs) -> uint32_t {
                  return (uint32_t(vb_raw[byte_ofs]) << 24u) |
                         (uint32_t(vb_raw[byte_ofs + 1u]) << 16u) |
                         (uint32_t(vb_raw[byte_ofs + 2u]) << 8u) | uint32_t(vb_raw[byte_ofs + 3u]);
                };
                auto fast_f32 = [&](uint32_t byte_ofs) -> float {
                  const uint32_t bits = fast_u32(byte_ofs);
                  float f = 0.0f;
                  std::memcpy(&f, &bits, sizeof(f));
                  return f;
                };
                const float z_sign = neg_z ? -1.0f : 1.0f;
                uint64_t h = 14695981039346656037ull;
                auto emit_fast = [&](uint32_t start_idx, uint32_t end_idx) {
                  for (uint32_t idx = start_idx;
                       idx + 4u <= end_idx && new_quads.size() < fm4_vfx::kSkidMaxOutputQuads;
                       idx += 4u) {
                    if (!ib_ok(idx * 2u + 0u) || !ib_ok(idx * 2u + 2u) ||
                        !ib_ok(idx * 2u + 4u) || !ib_ok(idx * 2u + 6u)) {
                      continue;
                    }
                    const uint16_t v0 = fast_u16(idx * 2u + 0u);
                    const uint16_t v1 = fast_u16(idx * 2u + 2u);
                    const uint16_t v2 = fast_u16(idx * 2u + 4u);
                    const uint16_t v3 = fast_u16(idx * 2u + 6u);
                    if (v0 >= fm4_vfx::kSkidMaxVbVerts || v1 >= fm4_vfx::kSkidMaxVbVerts ||
                        v2 >= fm4_vfx::kSkidMaxVbVerts || v3 >= fm4_vfx::kSkidMaxVbVerts) {
                      continue;
                    }
                    const uint16_t vi[4] = {v0, v1, v2, v3};
                    ShiftSkidQuadState q{};
                    bool ok = true;
                    for (int k = 0; k < 4; ++k) {
                      const uint32_t vo = uint32_t(vi[k]) * fm4_vfx::kSkidVbStride;
                      if (!vb_ok(vo)) {
                        ok = false;
                        break;
                      }
                      q.v[k].pos[0] = fast_f32(vo + 0u);
                      q.v[k].pos[1] = fast_f32(vo + 4u);
                      q.v[k].pos[2] = fast_f32(vo + 8u) * z_sign;
                      q.v[k].u = fast_f32(vo + 12u);
                      q.v[k].v = fast_f32(vo + 16u);
                      q.v[k].argb = fast_u32(vo + 24u);
                      if (!std::isfinite(q.v[k].pos[0]) || !std::isfinite(q.v[k].pos[1]) ||
                          !std::isfinite(q.v[k].pos[2]) || !std::isfinite(q.v[k].u) ||
                          !std::isfinite(q.v[k].v)) {
                        ok = false;
                        break;
                      }
                    }
                    if (!ok) continue;
                    h = fm4_vfx::MixFnv64(h, uint64_t(v0) | (uint64_t(v2) << 16u));
                    h = fm4_vfx::MixFnv64(h, uint64_t(q.v[0].argb ^ q.v[2].argb));
                    h = fm4_vfx::MixFnv64(
                        h, uint64_t(std::llround(double(q.v[0].pos[0]) * 100.0)) ^
                               (uint64_t(std::llround(double(q.v[0].pos[2]) * 100.0)) << 24u));
                    new_quads.push_back(q);
                  }
                };
                if (sr < sw) {
                  emit_fast(sr, sw);
                } else {
                  emit_fast(sr, fm4_vfx::kSkidMaxIbIndices);
                  if (sw > 0u) emit_fast(0u, sw);
                }
                new_hash = new_quads.empty() ? 0u : h;
              } else if (sused > 0u) {
                (void)fm4_vfx::ExtractFm4Skidmarks(fm4_vfx::kSkidMarksSingletonAddr, rd_u32, rd_u16,
                                                   rd_f32, neg_z, new_quads, new_hash);
              }
              // Only commit if we didn't hit a transient sr==sw wrap tear with sused > 0.
              if (gen_changed || sused == 0u || !new_quads.empty()) {
                skid_cache_quads_ = std::move(new_quads);
                skid_cache_hash_ = new_hash;
              }
              skid_cache_valid_ = true;
              skid_cache_gen_ = track_gen;
              skid_cache_vb_ = svb;
              skid_cache_ib_ = sib;
              skid_cache_used_ = sused;
              skid_cache_read_ = sr;
              skid_cache_write_ = sw;
              skid_cache_neg_z_ = neg_z;
              skid_cache_last_ns_ = skid_now_ns;
            }
            snap.skid_quads = skid_cache_quads_;
            snap.skid_layout_hash = skid_cache_hash_;
            snap.frame_flags |= SHIFT_FRAME_FLAG_AUTH_SKIDMARKS;
          }
        }
        if (const uint32_t p_pres = g_vfx_registry.ActiveParticlePres(track_gen); p_pres != 0u) {
          if (fm4_vfx::ExtractFm4Particles(p_pres, rd_u32, rd_u16, rd_u8, rd_f32, neg_z,
                                           snap.particle_emitters, snap.particles,
                                           snap.particle_layout_hash)) {
            snap.frame_flags |= SHIFT_FRAME_FLAG_AUTH_PARTICLES;
          }
        }
        bool got_crowds = g_vfx_registry.CopyCachedCrowds(track_gen, seq, 120u,
                                                          snap.crowd_spectators,
                                                          snap.crowd_layout_hash);
        if (!got_crowds) {
          if (const uint32_t c_pres = g_vfx_registry.ActiveCrowdPres(track_gen); c_pres != 0u) {
            got_crowds = fm4_vfx::ExtractFm4Crowds(c_pres, rd_u32, rd_u16, rd_u8, rd_f32, neg_z,
                                                   snap.crowd_spectators, snap.crowd_layout_hash);
          }
        }
        if (got_crowds) {
          snap.frame_flags |= SHIFT_FRAME_FLAG_AUTH_CROWDS;
        }
        if (fm4_vfx::ExtractFm4AnimatedModels(g_vfx_registry, track_gen, rd_u32, rd_u8, rd_f32,
                                              neg_z, snap.animated_objects) ||
            g_vfx_registry.LiveAnimCount() > 0u) {
          snap.frame_flags |= SHIFT_FRAME_FLAG_AUTH_ANIM_PGEO;
        }

        static std::atomic<uint64_t> last_vfx_log_gen{0u};
        static std::atomic<uint32_t> last_vfx_log_mask{0u};
        const uint32_t vmask = (snap.crowd_spectators.size() > 0u ? 8u : 0u) |
                               (snap.skid_quads.size() > 0u ? 4u : 0u) |
                               (snap.particles.size() > 0u ? 2u : 0u) |
                               (snap.animated_objects.size() > 0u ? 1u : 0u);
        if (last_vfx_log_gen.load(std::memory_order_relaxed) != track_gen) {
          last_vfx_log_gen.store(track_gen, std::memory_order_relaxed);
          last_vfx_log_mask.store(0u, std::memory_order_relaxed);
        }
        const uint32_t prev_mask = last_vfx_log_mask.fetch_or(vmask, std::memory_order_relaxed);
        if (vmask != 0u && (prev_mask | vmask) != prev_mask) {
          REXLOG_INFO(
              "FM4 M5 VFX active (gen={}, crowds={}, skids={}, particles={} ({} emitters), "
              "anim_models={})",
              track_gen, snap.crowd_spectators.size(), snap.skid_quads.size(),
              snap.particles.size(), snap.particle_emitters.size(), snap.animated_objects.size());
        }
      }

      // M6: Stage 4 Retail 947_HUD, Scoring, Dynamic Laps, 3-2-1 Countdown, Rivals/Bowling/Autocross,
      // and Dynamic Readback Exemption Gating (fh1_readback_resolve_sizes).
      {
        auto rd_u16 = [mem](uint32_t a, uint16_t& v) { return SafeReadGuestU16(mem, a, v); };
        const std::string ui_summary = crimson::ui4::CurrentSummary();
        const auto ui_flags = fm4_hud::ClassifyFm4Ui4Screen(ui_summary);
        if (ui_flags.pause_menu_active) snap.is_paused = true;
        if (ui_flags.rewind_active) snap.is_rewinding = true;
        snap.hud_screen_active = ui_flags.hud_947_active;
        snap.pure_driving_stage4 = ui_flags.hud_947_active && !ui_flags.pause_menu_active &&
                                   !ui_flags.rewind_active && !snap.is_showroom &&
                                   !snap.is_paused && !snap.is_rewinding;
        const bool player_cockpit =
            !snap.cars.empty() && (snap.cars[0].is_cockpit_view != 0u);

        fm4_hud::Fm4HudExtractContext hctx{};
        hctx.race_session_addr = race_sess;
        hctx.hud_enabled = snap.pure_driving_stage4;
        hctx.is_showroom = snap.is_showroom;
        hctx.is_paused = snap.is_paused;
        hctx.is_rewinding = snap.is_rewinding;
        hctx.negate_world_z = neg_z;
        hctx.total_coll_objs = snap.pvs_total_instances;
        hctx.disturbed_coll_objs = snap.pvs_disturbed_coll_objs;
        hctx.extracted_cars = &snap.extracted_cars;
        if (fm4_hud::ExtractFm4HudState(hctx, rd_u32, rd_u16, rd_u8, rd_f32, snap.hud,
                                        snap.circuit_hud_ext, snap.hud_blips)) {
          snap.frame_flags |= SHIFT_FRAME_FLAG_AUTH_HUD;
          static std::atomic<uint64_t> last_hud_log_sig{0u};
          const uint64_t hsig = (track_gen << 24) ^ (uint64_t(snap.hud.total_laps) << 12) ^
                                (uint64_t(snap.circuit_hud_ext.challenge_mode) << 8) ^
                                uint64_t(snap.hud.blip_count);
          if (last_hud_log_sig.exchange(hsig, std::memory_order_relaxed) != hsig) {
            REXLOG_INFO(
                "FM4 M6 HUD active (gen={}, screen='{}', lap={}/{}, place={}/{}, rpm={:.0f}, "
                "kph={:.1f}, blips={}, challenge={}, pins={}/{}, c321={})",
                track_gen, ui_summary, snap.hud.lap, snap.hud.total_laps, snap.hud.place,
                snap.hud.total_cars, snap.hud.rpm, snap.hud.speed_mps * 3.6f, snap.hud.blip_count,
                unsigned(snap.circuit_hud_ext.challenge_mode),
                unsigned(snap.circuit_hud_ext.pins_knocked),
                unsigned(snap.circuit_hud_ext.pins_total), unsigned(snap.hud.countdown_digit));
          }
        }

        // Dynamic Stage 4 Readback Exemption Gating: keep readbacks active for menus,
        // Homespace/Autovista, cockpit digital gauges, and first 60 frames post-track-load,
        // then clear them in steady driving so Stage 4 full-skip avoids stalls.
        if (track_gen != readback_track_gen_) {
          readback_track_gen_ = track_gen;
          frames_since_track_load_ = 0u;
        } else if (frames_since_track_load_ < 1000000u) {
          ++frames_since_track_load_;
        }
        const uint32_t cfg_cmp_rb = REXCVAR_GET(crimson_native_renderer_compare);
        const uint32_t cap_st_rb = dual_cap_state_.load(std::memory_order_acquire);
        const bool parity_rb = ShouldForceLockstepForParity(seq);
        const uint32_t stage_rb = REXCVAR_GET(crimson_native_renderer_bypass_stage);
        const bool ui4_elide_rb = ui4_bridge::Ui4PassiveBridge::Instance().IsNativeElideEnabled();
        const bool stage5_zx_rb = ShouldEnableStage5ZeroXenos(
            REXCVAR_GET(crimson_native_renderer) == "native", stage_rb, ui4_elide_rb,
            (cfg_cmp_rb == 0u && (cap_st_rb != 0u || parity_rb)) ? 3u : cfg_cmp_rb,
            cap_st_rb != 0u, parity_rb);
        const bool want_exempt = ShouldEnableReadbackExemptions(
            ui_flags.menu_or_livery_active, snap.is_showroom, player_cockpit,
            frames_since_track_load_, 60u, stage5_zx_rb);
        const int want_int = want_exempt ? 1 : 0;
        if (last_readback_exempt_ != want_int) {
          last_readback_exempt_ = want_int;
          readback_exempt_active_.store(want_exempt, std::memory_order_release);
          rex::cvar::SetFlagByName("fh1_readback_resolve_sizes",
                                   want_exempt ? "32x512,608x288,288x160" : "");
          rex::cvar::SetFlagByName("fh1_readback_enclosing_sizes",
                                   want_exempt ? "2048x2048,1024x1024" : "");
          REXLOG_INFO(
              "FM4 M6 dynamic readback gating -> {} (screen='{}', showroom={}, cockpit={}, "
              "post_load_frames={})",
              want_exempt ? "EXEMPT(32x512,608x288,288x160)" : "CLEARED(steady_driving)",
              ui_summary, snap.is_showroom ? 1 : 0, player_cockpit ? 1 : 0,
              frames_since_track_load_);
        }
      }

      static std::atomic<uint64_t> last_car_log_sig{0u};
      const uint64_t sig = (track_gen << 24) ^ (uint64_t(snap.cars.size()) << 8) ^
                           (snap.cars.empty() ? 0u : uint64_t(snap.cars[0].is_cockpit_view)) ^
                           (uint64_t(snap.anim_bones.size()) << 16);
      if (!snap.cars.empty() && last_car_log_sig.exchange(sig, std::memory_order_relaxed) != sig) {
        REXLOG_INFO(
            "FM4 M4 cars extracted (gen={}, count={}, [0]='{}' pos=[{:.1f},{:.1f},{:.1f}] "
            "slod={} cockpit={} bones={} livery={} gauge={} race_sess=0x{:08X})",
            track_gen, snap.cars.size(), snap.cars[0].media_name, snap.cars[0].position[0],
            snap.cars[0].position[1], snap.cars[0].position[2], snap.cars[0].prefer_slod,
            snap.cars[0].is_cockpit_view, snap.anim_bones.size(),
            snap.extracted_cars[0].livery_tex.valid ? 1 : 0,
            snap.extracted_cars[0].gauge_tex.valid ? 1 : 0, race_sess);
      }
    }

    {
      std::lock_guard rl(ring_mutex_);
      ring_[size_t(seq % kRingSize)] = snap;
      latest_ring_seq_.store(seq, std::memory_order_release);
    }

    // M6: Drive Xenos 3D bypass + HUD-transmittance capture and Stage 4 zero-Xenos driving
    // bypass cleanly across Stage 3 (Pause/Telemetry/Rewind/Pre-Race/Homespace), Stage 4
    // (pure 947_HUD driving), and compare=4/5 (Xenos HUD transmittance vs Native Stage 4 HUD).
    {
      const uint32_t cfg_cmp = REXCVAR_GET(crimson_native_renderer_compare);
      const uint32_t cap_st = dual_cap_state_.load(std::memory_order_acquire);
      const bool parity_force = ShouldForceLockstepForParity(seq);
      uint32_t eff_cmp = cfg_cmp;
      if (eff_cmp == 0u && (cap_st != 0u || parity_force)) eff_cmp = 3u;
      const uint32_t bypass_stage = REXCVAR_GET(crimson_native_renderer_bypass_stage);
      const bool renderer_is_native = (REXCVAR_GET(crimson_native_renderer) == "native");
      const bool want_ui4_elide =
          renderer_is_native && (bypass_stage >= 5u) && (eff_cmp == 0u) && (cap_st == 0u) &&
          !parity_force &&
          (!renderer_ready_.load(std::memory_order_acquire) || api_.submit_ui4_stream != nullptr);
      ui4_bridge::Ui4PassiveBridge::Instance().SetNativeExecutorReady(want_ui4_elide);
      const bool stage5_zx = ShouldEnableStage5ZeroXenos(
          renderer_is_native, bypass_stage,
          ui4_bridge::Ui4PassiveBridge::Instance().IsNativeElideEnabled(), eff_cmp,
          cap_st != 0u, parity_force);
      const bool native_ready =
          renderer_is_native && renderer_ready_.load(std::memory_order_acquire) &&
          !world_switch_in_flight_.load(std::memory_order_acquire) && snap.valid_3d;
      const bool can_bypass =
          stage5_zx || (native_ready && ((eff_cmp == 4u || eff_cmp == 5u) ||
                                         (eff_cmp == 0u && bypass_stage >= 1u)));
      const bool stage4_eligible =
          can_bypass && (eff_cmp == 0u) && (bypass_stage >= 4u) && snap.pure_driving_stage4;
      if (stage4_eligible) {
        if (stage4_stable_frames_ < 15u) ++stage4_stable_frames_;
      } else {
        stage4_stable_frames_ = 0u;
      }
      const bool want_full_bypass =
          stage5_zx || (stage4_eligible && (stage4_stable_frames_ >= 15u));
      const bool was_full_bypass = full_bypass_active_.load(std::memory_order_acquire);
      if (was_full_bypass && !want_full_bypass) {
        stage4_exit_hold_seq_.store(seq, std::memory_order_release);
      }
      SetBypassState(can_bypass, want_full_bypass);
    }

    // M7: Push guest-authoritative driving audio state (player + wheels[4] + up to 12 other cars
    // + world/ribbon + snapshot mode + VO ducking + collision/landing events) to native audio bridge!
    if (crimson::native_audio::forzatech_audio_bridge::IsActive()) {
      crimson::native_audio::forzatech_audio_bridge::DrivingAudioInput ain{};
      ain.valid_driving = snap.valid_3d && !snap.is_showroom && !snap.cars.empty();
      ain.pure_driving = snap.pure_driving_stage4;
      ain.is_paused = snap.is_paused || crimson::guest_native::IsGuestAudioPaused();
      ain.is_rewinding = snap.is_rewinding;
      ain.in_race = (snap.hud.in_race != 0u);
      ain.pre_event = !snap.hud_screen_active && !snap.is_showroom;
      ain.vo_ducking = (crimson::guest_native::GetGuestVoDuckScalar() < 0.92f);
      const bool audio_world_ready = (track_gen > 1u) || snap.valid_3d;
      ain.world_name = audio_world_ready ? track : std::string{};
      ain.ribbon_name = audio_world_ready ? ribbon : std::string{};
      ain.time_of_day_sec = snap.time_of_day_sec;
      ain.dt_sec = 1.0f / 60.0f;

      if (!snap.cars.empty()) {
        const auto& pc = snap.cars[0];
        ain.car_media = pc.media_name;
        ain.is_cockpit = (pc.is_cockpit_view != 0u);
        ain.camera_view = pc.is_cockpit_view ? 1u : 0u;
        for (int k = 0; k < 3; ++k) {
          ain.position[k] = static_cast<float>(pc.position[k]);
          ain.velocity[k] = pc.velocity[k];
        }
        float rx[3]{}, ry[3]{}, rz[3]{};
        QuatToBasisRows(pc.orientation_quat, rx, ry, rz);
        for (int k = 0; k < 3; ++k) {
          ain.right[k] = rx[k];
          ain.forward[k] = rz[k];
        }
        ain.has_camera_pose = true;
        for (int k = 0; k < 3; ++k) {
          ain.camera_position[k] = static_cast<float>(snap.eye_d[k]);
          ain.camera_right[k] = rx[k];
          ain.camera_forward[k] = rz[k];
        }
        ain.idle_rpm = 850.0;
        ain.redline_rpm = (snap.hud.redline_rpm > 2000.0f) ? double(snap.hud.redline_rpm) : 7500.0;
        ain.rpm = (snap.hud.rpm > 100.0f) ? double(snap.hud.rpm)
                                          : std::max(ain.idle_rpm, double(pc.rpm_norm) * ain.redline_rpm);
        ain.throttle = double(pc.throttle);
        ain.speed_mps = double(pc.speed_mps);
        ain.gear = pc.gear;
        ain.shifting = (pc.shifting != 0u);
        ain.active_aero_deploy = pc.active_aero_deploy;
        if (!snap.extracted_cars.empty() && snap.extracted_cars[0].has_damage) {
          ain.engine_damage = snap.extracted_cars[0].damage.overall_damage;
        }
        uint32_t contact_cnt = 0u;
        float max_bottom = 0.0f;
        for (int w = 0; w < 4; ++w) {
          const auto& sw = pc.wheels[w];
          auto& dw = ain.wheels[w];
          dw.slip_ratio = sw.slip_ratio;
          dw.slip_angle = sw.slip_angle;
          dw.wheel_rpm = sw.omega_rad_s * 9.549296585513721f;
          dw.load = sw.contact ? 0.65f : 0.0f;
          dw.contact = sw.contact;
          dw.surface_group = sw.surface_index;
          dw.surface_index = static_cast<int16_t>(sw.surface_index);
          if (sw.contact) ++contact_cnt;
          max_bottom = std::max(max_bottom, dw.bottom_out_force);
        }
        const size_t n_other = std::min<size_t>(snap.cars.size() > 1u ? snap.cars.size() - 1u : 0u, 12u);
        ain.other_cars.reserve(n_other);
        for (size_t i = 1u; i <= n_other; ++i) {
          const auto& oc = snap.cars[i];
          crimson::native_audio::forzatech_audio_bridge::OtherCarInput oi{};
          oi.car_id = static_cast<uint32_t>(oc.car_id);
          std::memcpy(oi.media_name, oc.media_name, sizeof(oi.media_name));
          oi.media_name[sizeof(oi.media_name) - 1u] = '\0';
          oi.idle_rpm = 900.0f;
          oi.redline_rpm = 7500.0f;
          for (int k = 0; k < 3; ++k) {
            oi.position[k] = static_cast<float>(oc.position[k]);
            oi.velocity[k] = oc.velocity[k];
          }
          oi.rpm = std::max(900.0f, oc.rpm_norm * 7500.0f);
          oi.speed_mph = oc.speed_mps * 2.2369363f;
          oi.throttle = oc.throttle;
          oi.slip = std::fabs(oc.wheels[2].slip_ratio);
          oi.surface_group = oc.wheels[2].surface_index;
          ain.other_cars.push_back(oi);
        }

        // Guest-state-driven collision & landing triggers (zero guessing).
        if (track_gen != audio_coll_track_gen_) {
          audio_coll_track_gen_ = track_gen;
          audio_coll_tracker_.Reset();
        }
        if (ain.valid_driving && !ain.is_paused && !ain.is_rewinding) {
          const auto cev = audio_coll_tracker_.Update(
              snap.pvs_disturbed_coll_objs, ain.engine_damage, pc.speed_mps, contact_cnt,
              max_bottom, ain.dt_sec);
          if (cev.fire_collision) {
            crimson::native_audio::forzatech_audio_bridge::TriggerCollision(
                cev.collision_speed_mps, ain.position, false, cev.collision_is_break, -1, nullptr);
          }
          if (cev.fire_landing) {
            crimson::native_audio::forzatech_audio_bridge::TriggerLanding(
                cev.landing_impact_mps, cev.landing_air_time_s, ain.position,
                ain.wheels[0].surface_group);
          }
        }
      }
      crimson::native_audio::forzatech_audio_bridge::UpdateFromGuestScene(ain);
    }

    // Wave P1: Outbound Forza Data Out / SimHub UDP stream driven by verified TU4 ICarDynamics
    // (dyn + 3760 + w * 1056) & CScoringManager.
    if (crimson::telemetry::Wanted()) {
      crimson::telemetry::CarSample sample{};
      sample.driving = snap.valid_3d && !snap.is_showroom && !snap.is_paused && !snap.cars.empty();
      if (sample.driving) {
        const auto& pc = snap.cars[0];
        sample.idle_rpm = 850.0f;
        sample.redline_rpm = (snap.hud.redline_rpm > 2000.0f) ? snap.hud.redline_rpm : 7500.0f;
        sample.rpm = (snap.hud.rpm > 100.0f)
                         ? snap.hud.rpm
                         : std::max(sample.idle_rpm, pc.rpm_norm * sample.redline_rpm);
        sample.gear = pc.gear;
        sample.speed_mps = pc.speed_mps;
        sample.throttle = pc.throttle;
        float rx[3]{}, ry[3]{}, rz[3]{};
        QuatToBasisRows(pc.orientation_quat, rx, ry, rz);
        sample.velocity_forward_mps =
            pc.velocity[0] * rz[0] + pc.velocity[1] * rz[1] + pc.velocity[2] * rz[2];
        for (int w = 0; w < 4; ++w) {
          sample.wheel_slip[w] = pc.wheels[w].slip_ratio;
          sample.wheel_slip_angle[w] = pc.wheels[w].slip_angle;
          sample.wheel_speed_rad_s[w] = pc.wheels[w].omega_rad_s;
        }
        auto* ks_t = rex::system::kernel_state();
        auto* mem_t = ks_t ? ks_t->memory() : nullptr;
        if (mem_t && !snap.extracted_cars.empty() && snap.extracted_cars[0].car_addr != 0u) {
          uint32_t dyn = 0u;
          if (SafeReadGuestU32(mem_t, snap.extracted_cars[0].car_addr + fm4_cars::kCarDynamicsPtrOfs,
                               dyn) &&
              dyn != 0u) {
            auto rd_f = [mem_t](uint32_t a, float& v) { return SafeReadGuestF32(mem_t, a, v); };
            auto rd_u8 = [mem_t](uint32_t a, uint8_t& v) { return SafeReadGuestU8(mem_t, a, v); };
            crimson::telemetry::PopulateFm4DynamicsControls(dyn, rd_f, rd_u8, sample);
          }
        }
        sample.best_lap_s = snap.hud.best_lap_s;
        sample.last_lap_s = snap.hud.last_lap_s;
        sample.current_lap_s = snap.hud.current_lap_s;
        sample.current_race_time_s = snap.hud.race_time_s;
        sample.lap_number = static_cast<uint16_t>(std::max(0, snap.hud.lap));
        sample.race_position = static_cast<uint8_t>(std::clamp(snap.hud.place, 0, 255));
      }
      crimson::telemetry::Send(sample);
    }

    const float capture_guest_ms = float(double(SteadyNowNs() - cap_start_ns) * 1e-6);
    last_capture_ms_.store(double(capture_guest_ms), std::memory_order_relaxed);
    if (crimson::diagnostics::IsCpuProfilerEnabled()) {
      crimson::diagnostics::CpuProfilerWorldContext wctx{};
      wctx.has_world_pos = snap.valid_3d;
      if (snap.valid_3d) {
        wctx.world_pos[0] = snap.eye_d[0];
        wctx.world_pos[1] = snap.eye_d[1];
        wctx.world_pos[2] = snap.eye_d[2];
      }
      wctx.loaded_cars = static_cast<uint32_t>(snap.cars.size());
      wctx.prop_count = static_cast<uint32_t>(snap.smashable_bodies.size() +
                                              snap.crowd_spectators.size() +
                                              snap.animated_objects.size());
      crimson::diagnostics::PublishCpuProfilerWorldContext(wctx);
    }
    crimson::stall::NoteFrame();
    crimson::diagnostics::RecordProfilerFrame(seq, capture_guest_ms,
                                              IsNativeActive() && snap.valid_3d);

    const bool lockstep = (REXCVAR_GET(crimson_native_renderer_compare) >= 1u) ||
                          (dual_cap_state_.load(std::memory_order_acquire) != 0u);
    OnVdSwapParity(seq, snap.valid_3d, lockstep);
  }

  void SetBypassState(bool active, bool full_bypass) {
    const bool prev = bypass_active_.exchange(active, std::memory_order_acq_rel);
    if (prev != active && graphics_system_) {
      graphics_system_->SetNative3dBypassActive(active);
    }
    const bool eff_full = active && full_bypass;
    const bool prev_full = full_bypass_active_.exchange(eff_full, std::memory_order_acq_rel);
    if (prev_full != eff_full && graphics_system_) {
      graphics_system_->SetNativeFullBypassActive(eff_full);
    }
  }

  void RequestAsyncWorldSwitch(const std::string& target_spec, double fx, double fz, uint32_t tod) {
    if (target_spec.empty() || !renderer_ready_.load(std::memory_order_acquire) || !api_.set_world) {
      return;
    }
    if (world_switch_in_flight_.load(std::memory_order_acquire)) return;
    {
      std::lock_guard cl(ctx_mutex_);
      if (target_spec == loaded_world_spec_) return;
    }
    if (world_switch_in_flight_.exchange(true, std::memory_order_acq_rel)) return;
    if (world_switch_thread_.joinable()) world_switch_thread_.join();
    int32_t p_car_id = 0;
    uint64_t p_car_sid = 0u;
    std::string p_car_media;
    {
      std::lock_guard plk(player_car_mutex_);
      p_car_id = last_player_car_id_;
      p_car_sid = last_player_car_sid_;
      p_car_media = last_player_car_media_;
    }
    world_switch_thread_ =
        std::thread([this, target_spec, fx, fz, tod, p_car_id, p_car_sid, p_car_media]() {
          std::lock_guard cl(ctx_mutex_);
          if (ctx_ && api_.set_world && !shutting_down_.load(std::memory_order_acquire)) {
            if (api_.prewarm_car && p_car_sid != 0u && !p_car_media.empty()) {
              (void)api_.prewarm_car(ctx_, p_car_id, p_car_media.c_str(), p_car_sid);
            }
            char werr[256]{};
            if (api_.set_world(ctx_, target_spec.c_str(), fx, fz, werr, sizeof(werr)) == 0) {
              loaded_world_spec_ = target_spec;
              livery_cache_.clear();
              damage_cache_.clear();
              prewarmed_cars_.clear();
              gauge_frame_counter_ = 0u;
              if (api_.reset_auto_exposure) api_.reset_auto_exposure(ctx_);
              REXLOG_INFO("ForzaTech FM4 switched world to {} (tod_index={})", loaded_world_spec_,
                          tod);
              // Drain & upload the player car during the loading screen so the first gameplay
              // frame never takes a >100 ms native_car_upload hitch!
              if (api_.prime_spawn && p_car_sid != 0u && !p_car_media.empty()) {
                uint8_t ready = 0u;
                char serr[256]{};
                const uint64_t tp0 = SteadyNowNs();
                for (int attempt = 0;
                     attempt < 150 && !shutting_down_.load(std::memory_order_acquire); ++attempt) {
                  if (api_.prime_spawn(ctx_, loaded_world_spec_.c_str(), fx, fz, p_car_id,
                                       p_car_media.c_str(), p_car_sid, &ready, serr,
                                       sizeof(serr)) != 0 ||
                      ready != 0u) {
                    break;
                  }
                  std::this_thread::sleep_for(std::chrono::milliseconds(10));
                }
                if (ready != 0u) {
                  prewarmed_cars_.insert(p_car_sid);
                  REXLOG_INFO("ForzaTech FM4 primed player car '{}' during world switch in {:.1f} ms",
                              p_car_media, double(SteadyNowNs() - tp0) * 1e-6);
                }
              }
            } else {
              REXLOG_WARN("ForzaTech FM4 set_world({}) failed: {}", target_spec, werr);
              loaded_world_spec_ = target_spec;
            }
          }
          world_switch_in_flight_.store(false, std::memory_order_release);
        });
  }

  bool IsDllLoaded() const { return dll_loaded_.load(std::memory_order_acquire); }
  bool IsRendererReady() const { return renderer_ready_.load(std::memory_order_acquire); }
  bool IsNativeActive() const {
    return renderer_ready_.load(std::memory_order_acquire) &&
           REXCVAR_GET(crimson_native_renderer) == "native";
  }
  bool IsBypassActive() const { return bypass_active_.load(std::memory_order_acquire); }
  bool IsFullBypassActive() const { return full_bypass_active_.load(std::memory_order_acquire); }
  bool HasReadbackExemptions() const {
    return readback_exempt_active_.load(std::memory_order_acquire);
  }
  bool IsStage5ZeroXenosActive() const {
    const uint32_t cfg_cmp = REXCVAR_GET(crimson_native_renderer_compare);
    const uint32_t cap_st = dual_cap_state_.load(std::memory_order_acquire);
    const bool renderer_native = (REXCVAR_GET(crimson_native_renderer) == "native");
    const uint32_t bypass_stage = REXCVAR_GET(crimson_native_renderer_bypass_stage);
    const bool ui4_elide = ui4_bridge::Ui4PassiveBridge::Instance().IsNativeElideEnabled();
    return ShouldEnableStage5ZeroXenos(renderer_native, bypass_stage, ui4_elide, cfg_cmp,
                                       cap_st != 0u, IsParityBundleConfigured());
  }

  void PublishUi4Stream(const ShiftUi4FixedFuncCommandStream& stream) {
    ui4_stream_latch_.Publish(stream);
  }

  bool RenderCarThumbnailRgba(int32_t car_id, const char* media_name, uint32_t track_id,
                              uint32_t width, uint32_t height, uint64_t stable_id,
                              std::vector<uint8_t>& out_rgba, std::string* err_out) {
    if (!renderer_ready_.load(std::memory_order_acquire) || !api_.car_thumbnail_rgba) {
      if (err_out) *err_out = "shift_render_car_thumbnail_rgba unavailable";
      return false;
    }
    ShiftCarThumbnailDesc desc{};
    desc.struct_size = sizeof(ShiftCarThumbnailDesc);
    desc.track_id = track_id;
    desc.width = width;
    desc.height = height;
    desc.car_id = car_id;
    desc.stable_id = stable_id;
    if (media_name && media_name[0] != '\0') {
      std::snprintf(desc.media_name, sizeof(desc.media_name), "%s", media_name);
    }
    out_rgba.resize(size_t(width) * size_t(height) * 4u, 0u);
    std::lock_guard cl(ctx_mutex_);
    if (!ctx_) return false;
    char err_buf[256]{};
    const int32_t rc = api_.car_thumbnail_rgba(ctx_, &desc, out_rgba.data(), out_rgba.size(),
                                               err_buf, sizeof(err_buf));
    if (rc != 0) {
      if (err_out) *err_out = err_buf;
      return false;
    }
    return true;
  }

  bool ComposeCarLiveryNative(uint64_t stable_id, uint32_t base_rgb, uint32_t width,
                              uint32_t height, const void* layers_ptr, uint32_t layer_count,
                              std::string* err_out) {
    (void)base_rgb;
    (void)height;
    if (!renderer_ready_.load(std::memory_order_acquire) || !api_.compose_car_livery) {
      if (err_out) *err_out = "shift_render_compose_car_livery unavailable";
      return false;
    }
    std::lock_guard cl(ctx_mutex_);
    if (!ctx_) return false;
    char err_buf[256]{};
    const auto* layers = static_cast<const ShiftVinylLayerDesc*>(layers_ptr);
    const int32_t rc = api_.compose_car_livery(ctx_, stable_id, nullptr, layers, layer_count,
                                               width, err_buf, sizeof(err_buf));
    if (rc != 0) {
      if (err_out) *err_out = err_buf;
      return false;
    }
    return true;
  }

  void ObserveMovieOpened(std::string_view guest_path, bool skip_requested) {
    if (skip_requested || guest_path.empty()) return;
    crimson::fm4_render_test::ObserveMovieOpened(guest_path);
    if (!renderer_ready_.load(std::memory_order_acquire) || !api_.fmv_open_vfs) return;
    if (REXCVAR_GET(crimson_native_renderer_compare) != 0u) return;
    // Normalize Xbox guest path ("game:\media\...") -> VFS relative path ("media/...").
    std::string vpath(guest_path);
    for (char& ch : vpath) {
      if (ch == '\\') ch = '/';
    }
    if (vpath.size() >= 6u && (vpath[0] == 'g' || vpath[0] == 'G') &&
        (vpath[1] == 'a' || vpath[1] == 'A') && (vpath[2] == 'm' || vpath[2] == 'M') &&
        (vpath[3] == 'e' || vpath[3] == 'E') && vpath[4] == ':' && vpath[5] == '/') {
      vpath.erase(0u, 6u);
    }
    std::lock_guard cl(ctx_mutex_);
    if (!ctx_) return;
    char err[256]{};
    if (api_.fmv_open_vfs(ctx_, vpath.c_str(), "en", 1280u, 720u, 0u, err, sizeof(err)) == 0) {
      fmv_active_.store(true, std::memory_order_release);
      fmv_finished_.store(false, std::memory_order_release);
      REXLOG_INFO("ForzaTech FM4 native FMV opened: {}", vpath);
    } else {
      REXLOG_INFO("ForzaTech FM4 native FMV opened: {} (guest-decoded fallback)", vpath);
    }
  }

  void CloseNativeFmv() {
    if (!fmv_active_.exchange(false, std::memory_order_acq_rel)) return;
    std::lock_guard cl(ctx_mutex_);
    if (ctx_ && api_.fmv_close) api_.fmv_close(ctx_);
  }

  bool IsNativeFmvActive() const { return fmv_active_.load(std::memory_order_acquire); }
  bool ConsumeNativeFmvFinished() { return fmv_finished_.exchange(false, std::memory_order_acq_rel); }

  bool ReadNativeFmvAudioStereo(float* out_lr, uint32_t frames) {
    if (!fmv_active_.load(std::memory_order_acquire) || !api_.fmv_read_audio_stereo || !out_lr ||
        frames == 0u) {
      return false;
    }
    std::lock_guard cl(ctx_mutex_);
    if (!ctx_) return false;
    return api_.fmv_read_audio_stereo(ctx_, out_lr, static_cast<int32_t>(frames)) > 0;
  }

  bool BeginDualCapture(std::string* reason_out) {
    if (!have_device_.load(std::memory_order_acquire)) {
      if (reason_out) *reason_out = "Vulkan device not ready";
      return false;
    }
    if (!init_started_.load(std::memory_order_acquire)) StartInitAsync();
    if (!renderer_ready_.load(std::memory_order_acquire)) {
      if (reason_out) *reason_out = "Native ForzaTech renderer still initializing";
      return false;
    }
    dual_cap_warmup_left_ = 2u;
    dual_cap_state_.store(1u, std::memory_order_release);
    return true;
  }

  bool WaitForDualCaptureReady(DualCaptureMeta& out_meta, uint32_t timeout_ms) {
    std::unique_lock lk(dual_cap_mutex_);
    const bool ok = dual_cap_cv_.wait_for(
        lk, std::chrono::milliseconds(timeout_ms),
        [this] { return dual_cap_state_.load(std::memory_order_acquire) == 3u; });
    if (ok) out_meta = dual_cap_meta_;
    return ok;
  }

  void EndDualCapture() { dual_cap_state_.store(0u, std::memory_order_release); }
  bool IsDualCaptureActive() const {
    return dual_cap_state_.load(std::memory_order_acquire) != 0u;
  }

  void GetF3TelemetrySnapshot(NativeF3TelemetrySnapshot& out) {
    out = {};
    out.dll_loaded = IsDllLoaded();
    out.renderer_ready = IsRendererReady();
    out.bypass_stage = REXCVAR_GET(crimson_native_renderer_bypass_stage);
    out.quality_preset = REXCVAR_GET(crimson_native_renderer_quality);
    {
      std::lock_guard plk(parity_snap_mutex_);
      if (has_last_parity_snap_) {
        out.frame_flags = last_parity_snap_.frame_flags;
        std::snprintf(out.world_spec, sizeof(out.world_spec), "%s",
                      last_parity_snap_.world_spec.c_str());
      }
    }
    std::lock_guard cl(ctx_mutex_);
    if (ctx_ && api_.get_parity_summary) {
      ShiftParityManifestSummary sum{};
      if (api_.get_parity_summary(ctx_, &sum) == 0) {
        out.draws_drawn = sum.draws_drawn;
        out.visible_crowd_spectators = sum.crowd_spectators;
      }
    }
  }

  void GetNativeRenderUiSnapshot(NativeRenderUiSnapshot& out) {
    out = {};
    out.dll_loaded = IsDllLoaded();
    out.renderer_ready = IsRendererReady();
    out.native_active = IsNativeActive();
    out.full_bypass = out.native_active && REXCVAR_GET(crimson_native_renderer_bypass_stage) >= 4u;
    out.capture_ms = last_capture_ms_.load(std::memory_order_relaxed);
    std::lock_guard cl(ctx_mutex_);
    if (!loaded_world_spec_.empty()) {
      std::snprintf(out.world_name, sizeof(out.world_name), "%s", loaded_world_spec_.c_str());
    }
    if (ctx_ && api_.get_debug_stats) {
      ShiftRenderDebugStats st{};
      if (api_.get_debug_stats(ctx_, &st) == 0) {
        out.has_stats = true;
        out.streaming_active = (st.streaming_active != 0u);
        out.has_tod = (st.has_tod != 0u);
        out.has_lut = (st.has_lut != 0u);
        out.render_w = st.render_w;
        out.render_h = st.render_h;
        out.output_w = st.output_w;
        out.output_h = st.output_h;
        out.msaa = st.msaa;
        out.resident_draws = st.resident_draws;
        out.draws_drawn = st.draws_drawn;
        out.draws_culled = st.draws_culled;
        out.hiz_culled = st.hiz_culled;
        out.shadow_draws = st.shadow_draws;
        out.world_triangles = st.world_triangles;
        out.world_chunks = st.world_chunks;
        out.world_tex_count = st.world_tex_count;
        out.upload_queue = st.upload_queue;
        out.loaded_cars = st.loaded_cars;
        out.car_procedural_fallbacks = st.car_procedural_fallbacks;
        out.live_particles = st.live_particles;
        out.skid_segments = st.skid_segments;
        out.crowd_spectators = st.crowd_spectators;
        out.active_debris = st.active_debris;
        out.broken_props = st.broken_props;
        out.vram_used_bytes = st.vram_used_bytes;
        out.vram_budget_bytes = st.vram_budget_bytes;
        out.world_tex_bytes = st.world_tex_bytes;
        out.tod_hours = st.tod_hours;
        out.adapted_luminance = last_adapted_lum_.load(std::memory_order_relaxed);
        out.gpu_frame_ms = st.gpu_frame_ms;
        out.world_pos[0] = st.world_pos[0];
        out.world_pos[1] = st.world_pos[1];
        out.world_pos[2] = st.world_pos[2];
        std::snprintf(out.device_name, sizeof(out.device_name), "%s", st.device_name);
        std::snprintf(out.features, sizeof(out.features), "%s", st.features);
      }
    }
  }

  void SetSessionRecordingEnabled(bool enabled) {
    session_recording_enabled_.store(enabled, std::memory_order_release);
    std::lock_guard cl(ctx_mutex_);
    if (ctx_ && api_.set_session_recording) {
      api_.set_session_recording(ctx_, enabled ? 1u : 0u);
    }
  }

  size_t DrainRenderMissingEvents(std::vector<crimson::diagnostics::SessionMissingEvent>& out,
                                  uint32_t max_events) {
    if (max_events == 0u) return 0u;
    std::vector<ShiftMissingEvent> raw(max_events);
    uint32_t count = 0u;
    {
      std::lock_guard cl(ctx_mutex_);
      if (ctx_ && api_.drain_missing_events) {
        count = api_.drain_missing_events(ctx_, raw.data(), max_events);
      }
    }
    out.reserve(out.size() + count);
    for (uint32_t i = 0u; i < count; ++i) {
      crimson::diagnostics::SessionMissingEvent e{};
      e.category = raw[i].category;
      e.count = raw[i].count;
      e.first_frame = raw[i].first_frame;
      e.last_frame = raw[i].last_frame;
      e.car_id = raw[i].car_id;
      std::memcpy(e.world_pos, raw[i].world_pos, sizeof(e.world_pos));
      std::memcpy(e.key, raw[i].key, sizeof(e.key));
      std::memcpy(e.detail, raw[i].detail, sizeof(e.detail));
      out.push_back(e);
    }
    return count;
  }

  bool DumpNativeFrameManifest(const std::filesystem::path& target_dir, bool deep) {
    std::lock_guard cl(ctx_mutex_);
    if (!ctx_ || !api_.dump_frame_manifest) return false;
    std::error_code ec;
    std::filesystem::create_directories(target_dir, ec);
    char err[256]{};
    const uint32_t flags = SHIFT_PARITY_DUMP_MANIFEST | (deep ? SHIFT_PARITY_DUMP_DEPTH : 0u);
    return api_.dump_frame_manifest(ctx_, target_dir.string().c_str(), flags, err, sizeof(err)) ==
           0;
  }

  std::atomic<bool> game_view_active_{false};
  std::atomic<bool> map_view_active_{false};
  std::atomic<bool> pause_menu_open_{false};
  std::atomic<bool> narrow_view_{false};
  std::atomic<uint32_t> game_mode_{0u};
  std::atomic<bool> debug_overlay_visible_{false};
  std::atomic<bool> readback_exempt_active_{true};

 private:
  static void OnDeviceReadyThunk(void* user, const rex::system::NativeVulkanDeviceInfo& info) {
    static_cast<BridgeImpl*>(user)->OnDeviceReady(info);
  }
  static void OnDeviceShutdownThunk(void* user) {
    static_cast<BridgeImpl*>(user)->OnDeviceShutdown();
  }
  static bool OnPrepareSwapThunk(void* user, const rex::system::NativePreSwapRequest& req,
                                 rex::system::NativePreSwapResult& out) {
    return static_cast<BridgeImpl*>(user)->OnPrepareSwap(req, out);
  }
  static void OnFinishSwapThunk(void* user, uint64_t seq) {
    static_cast<BridgeImpl*>(user)->OnFinishSwap(seq);
  }
  static void RecordCallbackThunk(void* vk_cmd, void* user) {
    auto* p = static_cast<RecordPayload*>(user);
    if (!p || !p->self) return;
    p->self->ExecuteRecord(vk_cmd, *p);
  }

  ShiftNativeGraphicsDesc BuildGraphicsDesc() const {
    ShiftNativeGraphicsDesc d{};
    d.struct_size = sizeof(ShiftNativeGraphicsDesc);
    d.quality_preset = uint8_t(REXCVAR_GET(crimson_native_renderer_quality));
    d.msaa = uint8_t(REXCVAR_GET(crimson_native_renderer_msaa));
    d.shadow_size = REXCVAR_GET(crimson_native_renderer_shadow_size);
    d.shadow_cascades = uint8_t(REXCVAR_GET(crimson_native_renderer_shadow_cascades));
    d.anisotropy = float(REXCVAR_GET(crimson_native_anisotropy));
    d.vrs = uint8_t(REXCVAR_GET(crimson_native_vrs));
    d.hdr_aa_mode = uint8_t(REXCVAR_GET(crimson_native_hdr_aa));
    d.rt_mode = uint8_t(REXCVAR_GET(crimson_native_rt_mode));
    d.rt_bounces = uint8_t(REXCVAR_GET(crimson_native_rt_bounces));
    d.rt_spp = uint8_t(REXCVAR_GET(crimson_native_rt_spp));
    d.rt_denoise = REXCVAR_GET(crimson_native_rt_denoise) ? 1u : 0u;
    d.ssao = uint8_t(REXCVAR_GET(crimson_native_ssao));
    d.ssr = uint8_t(REXCVAR_GET(crimson_native_ssr));
    d.volumetric_fog = uint8_t(REXCVAR_GET(crimson_native_volumetric_fog));
    d.tonemapper = uint8_t(REXCVAR_GET(crimson_native_tonemapper));
    d.weather_quality = uint8_t(REXCVAR_GET(crimson_native_weather_quality));
    d.weather_preset = uint8_t(REXCVAR_GET(crimson_native_weather_preset));
    d.atmosphere_quality = uint8_t(REXCVAR_GET(crimson_native_atmosphere_quality));
    d.cloud_shadows = uint8_t(REXCVAR_GET(crimson_native_cloud_shadows));
    d.pbr_ibl_quality = uint8_t(REXCVAR_GET(crimson_native_pbr_ibl_quality));
    d.foliage_quality = uint8_t(REXCVAR_GET(crimson_native_foliage_quality));
    d.bloom_grading_mode = uint8_t(REXCVAR_GET(crimson_native_bloom_grading));
    d.headlight_shadows = uint8_t(REXCVAR_GET(crimson_native_headlight_shadows));
    d.water_quality = uint8_t(REXCVAR_GET(crimson_native_water_quality));
    const bool any_granular_override =
        (d.vrs != 0u) || (d.hdr_aa_mode != 0u) || (d.rt_mode != 0u) || (d.ssao != 0u) ||
        (d.ssr != 0u) || (d.volumetric_fog != 0u) || (d.tonemapper != 0u) ||
        (d.weather_quality != 0u) || (d.weather_preset != 0u) || (d.atmosphere_quality != 0u) ||
        (d.cloud_shadows != 0u) || (d.pbr_ibl_quality != 0u) || (d.foliage_quality != 0u) ||
        (d.bloom_grading_mode != 0u) || (d.headlight_shadows != 0u) || (d.water_quality != 0u);
    d.apply_overrides =
        ShouldApplyGraphicsOverrides(d.quality_preset, any_granular_override) ? 1u : 0u;
    if (d.quality_preset == SHIFT_RENDER_QUALITY_RETAIL && d.apply_overrides == 0u) {
      d.model_lod = 2u;
      d.draw_distance = 2u;
      d.car_detail = 0u;
    } else {
      d.model_lod = 3u;
      d.draw_distance = 3u;
      d.car_detail = 1u;
    }
    d.wetness_override = -1.0f;
    if (IsParityStrictRetailEnabled()) {
      ApplyStrictRetailGraphics(d);
    }
    return d;
  }

  static uint64_t HashAbi30ExtraFields(const ShiftNativeGraphicsDesc& d) noexcept {
    uint64_t h = 14695981039346656037ull;
    const uint8_t fields[] = {
        d.vrs, d.hdr_aa_mode, d.rt_mode, d.rt_bounces, d.rt_spp, d.rt_denoise,
        d.ssao, d.ssr, d.volumetric_fog, d.tonemapper, d.weather_quality,
        d.weather_preset, d.atmosphere_quality, d.cloud_shadows, d.pbr_ibl_quality,
        d.foliage_quality, d.bloom_grading_mode, d.headlight_shadows, d.water_quality};
    for (uint8_t b : fields) {
      h ^= uint64_t(b);
      h *= 1099511628211ull;
    }
    return h;
  }

  void OnDeviceReady(const rex::system::NativeVulkanDeviceInfo& info) {
    vk_info_ = info;
    auto gipa = reinterpret_cast<PFN_vkGetInstanceProcAddr>(info.get_instance_proc_addr);
    auto gdpa = gipa ? reinterpret_cast<PFN_vkGetDeviceProcAddr>(
                           gipa(reinterpret_cast<VkInstance>(info.instance), "vkGetDeviceProcAddr"))
                     : nullptr;
    if (gdpa) {
      auto dev = reinterpret_cast<VkDevice>(info.device);
      vk_create_image_ = reinterpret_cast<PFN_vkCreateImage>(gdpa(dev, "vkCreateImage"));
      vk_destroy_image_ = reinterpret_cast<PFN_vkDestroyImage>(gdpa(dev, "vkDestroyImage"));
      vk_get_mem_reqs_ = reinterpret_cast<PFN_vkGetImageMemoryRequirements>(
          gdpa(dev, "vkGetImageMemoryRequirements"));
      vk_alloc_mem_ = reinterpret_cast<PFN_vkAllocateMemory>(gdpa(dev, "vkAllocateMemory"));
      vk_free_mem_ = reinterpret_cast<PFN_vkFreeMemory>(gdpa(dev, "vkFreeMemory"));
      vk_bind_mem_ = reinterpret_cast<PFN_vkBindImageMemory>(gdpa(dev, "vkBindImageMemory"));
      vk_create_view_ = reinterpret_cast<PFN_vkCreateImageView>(gdpa(dev, "vkCreateImageView"));
      vk_destroy_view_ = reinterpret_cast<PFN_vkDestroyImageView>(gdpa(dev, "vkDestroyImageView"));
    }
    if (gipa) {
      vk_get_phys_mem_props_ = reinterpret_cast<PFN_vkGetPhysicalDeviceMemoryProperties>(
          gipa(reinterpret_cast<VkInstance>(info.instance), "vkGetPhysicalDeviceMemoryProperties"));
    }
    have_device_.store(true, std::memory_order_release);
    if (REXCVAR_GET(crimson_native_renderer) == "native" ||
        REXCVAR_GET(crimson_native_renderer_compare) > 0u || IsParityBundleConfigured()) {
      StartInitAsync();
    }
  }

  void StartInitAsync() {
    if (init_started_.exchange(true)) return;
    init_thread_ = std::thread([this]() {
      if (!api_.Load()) return;
      dll_loaded_.store(true, std::memory_order_release);

      ShiftBorrowedVulkanDesc vk_desc{};
      vk_desc.abi_version = SHIFT_FORZATECH_RENDER_ABI_VERSION;
      vk_desc.instance = vk_info_.instance;
      vk_desc.physical_device = vk_info_.physical_device;
      vk_desc.device = vk_info_.device;
      vk_desc.get_instance_proc_addr =
          reinterpret_cast<ShiftVkGetInstanceProcAddrFn>(vk_info_.get_instance_proc_addr);
      vk_desc.graphics_queue_family = vk_info_.graphics_queue_family;
      vk_desc.graphics_queue = vk_info_.graphics_queue;
      vk_desc.transfer_queue = vk_info_.transfer_queue;
      vk_desc.queue_lock_user = vk_info_.queue_lock_user;
      vk_desc.lock_queue = vk_info_.lock_queue;
      vk_desc.unlock_queue = vk_info_.unlock_queue;
      vk_desc.enabled_features = ResolveFm4BorrowedVkFeatures(vk_info_.enabled_feature_bits);
      vk_desc.msaa = REXCVAR_GET(crimson_native_renderer_msaa);
      vk_desc.shadow_size = REXCVAR_GET(crimson_native_renderer_shadow_size);
      vk_desc.shadow_cascades = REXCVAR_GET(crimson_native_renderer_shadow_cascades);
      vk_desc.anisotropy = float(REXCVAR_GET(crimson_native_anisotropy));
      vk_desc.rt_mode = SHIFT_RENDER_RT_OFF;
      vk_desc.quality_preset = uint8_t(REXCVAR_GET(crimson_native_renderer_quality));
      vk_desc.reverse_z = 1u;

      std::string pcache_u8;
      if (!mount_.cache_dir.empty()) {
        std::error_code ec;
        std::filesystem::create_directories(mount_.cache_dir, ec);
        pcache_u8 = (mount_.cache_dir / "fm4_vk_pipeline_cache.bin").string();
        vk_desc.pipeline_cache_path = pcache_u8.c_str();
      }

      const uint64_t t_create0 = SteadyNowNs();
      ShiftRenderContext* created = nullptr;
      char err[512]{};
      if (api_.create(&vk_desc, &created, err, sizeof(err)) != 0 || !created) {
        REXLOG_ERROR("ForzaTech FM4 shift_render_create failed: {}", err);
        return;
      }
      const double create_ms = double(SteadyNowNs() - t_create0) * 1e-6;
      REXLOG_INFO("ForzaTech FM4 shift_render_create + VkPipelineCache ready in {:.1f} ms ({})",
                  create_ms, pcache_u8.empty() ? "uncached" : pcache_u8);

      const std::string game_root_u8 = mount_.game_root.string();
      const std::string tu_u8 = ResolveFm4TuPath(mount_.tu_path).string();
      const std::string disc2_u8 = ResolveFm4Disc2Path(mount_.disc2_path).string();
      const std::string dlc_u8 = mount_.dlc_dir.string();
      std::vector<std::string> mod_u8;
      const char* mod_ptrs[SHIFT_RENDER_MAX_EXTRA_ROOTS]{};
      for (size_t i = 0; i < mount_.mod_roots.size() && i < SHIFT_RENDER_MAX_EXTRA_ROOTS; ++i) {
        mod_u8.push_back(mount_.mod_roots[i].string());
        mod_ptrs[i] = mod_u8.back().c_str();
      }

      std::string init_track, init_ribbon;
      uint32_t init_tod = 0u;
      {
        std::lock_guard olk(g_obs_mutex);
        init_track = g_observed_track;
        init_ribbon = g_observed_ribbon;
        init_tod = g_observed_tod_index;
      }

      ShiftContentMountDesc md{};
      md.game_root = game_root_u8.c_str();
      md.tu_path = tu_u8.empty() ? nullptr : tu_u8.c_str();
      md.dlc_dir = dlc_u8.empty() ? nullptr : dlc_u8.c_str();
      md.disc2_path = disc2_u8.empty() ? nullptr : disc2_u8.c_str();
      md.mod_root_count = uint32_t(mod_u8.size());
      for (size_t i = 0; i < mod_u8.size(); ++i) md.mod_roots[i] = mod_ptrs[i];
      md.world_name = init_track.c_str();
      md.ribbon_name = init_ribbon.empty() ? nullptr : init_ribbon.c_str();
      md.title_id = SHIFT_TITLE_FM4;
      md.game_id = "fm4";
      md.tod_index = init_tod;

      if (api_.mount_content(created, &md, err, sizeof(err)) != 0) {
        REXLOG_ERROR("ForzaTech FM4 mount_content failed: {}", err);
        api_.destroy(created);
        return;
      }
      if (api_.set_graphics) {
        const ShiftNativeGraphicsDesc gfx = BuildGraphicsDesc();
        char gerr[256]{};
        if (api_.set_graphics(created, &gfx, gerr, sizeof(gerr)) == 0) {
          REXLOG_INFO(
              "FM4 init set_graphics applied (preset={}, msaa={}x, shadow={}, aniso={:.0f}, "
              "apply_overrides={})",
              unsigned(gfx.quality_preset), unsigned(gfx.msaa), gfx.shadow_size, gfx.anisotropy,
              unsigned(gfx.apply_overrides));
        } else {
          REXLOG_WARN("ForzaTech FM4 init set_graphics warning: {}", gerr);
        }
        fm4_promotion::GraphicsPresetKey init_key{};
        init_key.quality_preset = gfx.quality_preset;
        init_key.msaa = gfx.msaa;
        init_key.shadow_size = gfx.shadow_size;
        init_key.shadow_cascades = gfx.shadow_cascades;
        init_key.anisotropy = gfx.anisotropy;
        init_key.strict_retail = IsParityStrictRetailEnabled();
        init_key.abi30_extra_hash = HashAbi30ExtraFields(gfx);
        preset_debounce_.Reset(init_key);
      }
      if (api_.prewarm_ex) {
        (void)api_.prewarm_ex(created, 1280u, 720u, uint32_t(VK_FORMAT_A2B10G10R10_UNORM_PACK32), 0u,
                              err, sizeof(err));
      }
      uint64_t init_track_gen = 1u;
      {
        std::lock_guard olk(g_obs_mutex);
        init_track_gen = g_observed_track_gen;
      }
      if (api_.prime_spawn && !init_track.empty() && init_track_gen > 1u) {
        uint8_t spawn_ready = 0u;
        char serr[256]{};
        const uint64_t tp0 = SteadyNowNs();
        if (api_.prime_spawn(created, init_track.c_str(), 0.0, 0.0, 0, nullptr, 0u, &spawn_ready,
                             serr, sizeof(serr)) == 0) {
          REXLOG_INFO("ForzaTech FM4 Frame-0 prime_spawn('{}', ready={}) in {:.1f} ms", init_track,
                      unsigned(spawn_ready), double(SteadyNowNs() - tp0) * 1e-6);
        }
      }
      if (api_.reset_auto_exposure) api_.reset_auto_exposure(created);
      if (api_.set_session_recording) {
        // Keep render missing-event ledger ready for F12 bug bundles and session recording.
        api_.set_session_recording(created, 1u);
      }

      {
        std::lock_guard cl(ctx_mutex_);
        ctx_ = created;
        loaded_world_spec_ = init_ribbon.empty() ? init_track : (init_track + "/" + init_ribbon);
      }
      const bool ui4_ready =
          (api_.submit_ui4_stream != nullptr) &&
          (REXCVAR_GET(crimson_native_renderer) == "native") &&
          (REXCVAR_GET(crimson_native_renderer_bypass_stage) >= 5u) &&
          (REXCVAR_GET(crimson_native_renderer_compare) == 0u) && !IsParityBundleConfigured();
      ui4_bridge::Ui4PassiveBridge::Instance().SetNativeExecutorReady(ui4_ready);
      renderer_ready_.store(true, std::memory_order_release);
      REXLOG_INFO(
          "ForzaTech FM4 native renderer ready (ABI v{}, features=0x{:X}, world={}, disc2={}, "
          "tu={})",
          SHIFT_FORZATECH_RENDER_ABI_VERSION, vk_desc.enabled_features, loaded_world_spec_,
          disc2_u8.empty() ? "none" : disc2_u8, tu_u8.empty() ? "none" : tu_u8);
    });
  }

  void OnDeviceShutdown() {
    have_device_.store(false, std::memory_order_release);
    renderer_ready_.store(false, std::memory_order_release);
    dual_cap_state_.store(0u, std::memory_order_release);
    dual_cap_cv_.notify_all();
    if (init_thread_.joinable()) init_thread_.join();
    if (world_switch_thread_.joinable()) world_switch_thread_.join();
    {
      std::lock_guard cl(ctx_mutex_);
      if (ctx_ && api_.destroy) {
        api_.destroy(ctx_);
        ctx_ = nullptr;
      }
    }
    DestroyTargets();
    api_.Unload();
    dll_loaded_.store(false, std::memory_order_release);
    init_started_.store(false, std::memory_order_release);
  }

  bool EnsureTarget(VkColorTarget& t, uint32_t width, uint32_t height, VkFormat format) {
    if (width == 0u || height == 0u) return false;
    if (t.image != VK_NULL_HANDLE && t.width == width && t.height == height &&
        t.format == format) {
      return true;
    }
    auto dev = reinterpret_cast<VkDevice>(vk_info_.device);
    if (!dev || !vk_create_image_ || !vk_alloc_mem_ || !vk_bind_mem_ || !vk_create_view_ ||
        !vk_get_mem_reqs_ || !vk_get_phys_mem_props_) {
      return false;
    }
    if (t.view && vk_destroy_view_) vk_destroy_view_(dev, t.view, nullptr);
    if (t.image && vk_destroy_image_) vk_destroy_image_(dev, t.image, nullptr);
    if (t.memory && vk_free_mem_) vk_free_mem_(dev, t.memory, nullptr);
    t = {};

    VkPhysicalDeviceMemoryProperties mem_props{};
    vk_get_phys_mem_props_(reinterpret_cast<VkPhysicalDevice>(vk_info_.physical_device), &mem_props);

    VkImageCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    ci.imageType = VK_IMAGE_TYPE_2D;
    ci.format = format;
    ci.extent = {width, height, 1};
    ci.mipLevels = 1;
    ci.arrayLayers = 1;
    ci.samples = VK_SAMPLE_COUNT_1_BIT;
    ci.tiling = VK_IMAGE_TILING_OPTIMAL;
    ci.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
               VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    ci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ci.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (vk_create_image_(dev, &ci, nullptr, &t.image) != VK_SUCCESS) return false;

    VkMemoryRequirements req{};
    vk_get_mem_reqs_(dev, t.image, &req);
    uint32_t mem_type = UINT32_MAX;
    for (uint32_t i = 0; i < mem_props.memoryTypeCount; ++i) {
      if ((req.memoryTypeBits & (1u << i)) &&
          (mem_props.memoryTypes[i].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)) {
        mem_type = i;
        break;
      }
    }
    if (mem_type == UINT32_MAX) {
      vk_destroy_image_(dev, t.image, nullptr);
      t = {};
      return false;
    }
    VkMemoryAllocateInfo ai{};
    ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = mem_type;
    if (vk_alloc_mem_(dev, &ai, nullptr, &t.memory) != VK_SUCCESS ||
        vk_bind_mem_(dev, t.image, t.memory, 0) != VK_SUCCESS) {
      if (t.memory) vk_free_mem_(dev, t.memory, nullptr);
      vk_destroy_image_(dev, t.image, nullptr);
      t = {};
      return false;
    }
    VkImageViewCreateInfo vi{};
    vi.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    vi.image = t.image;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vi.format = format;
    vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    if (vk_create_view_(dev, &vi, nullptr, &t.view) != VK_SUCCESS) {
      vk_free_mem_(dev, t.memory, nullptr);
      vk_destroy_image_(dev, t.image, nullptr);
      t = {};
      return false;
    }
    t.format = format;
    t.width = width;
    t.height = height;
    return true;
  }

  bool EnsureTargets(uint32_t width, uint32_t height) {
    for (auto& t : targets_) {
      if (!EnsureTarget(t, width, height, VK_FORMAT_A2B10G10R10_UNORM_PACK32)) {
        DestroyTargets();
        return false;
      }
    }
    return true;
  }

  bool EnsureHudTargets(uint32_t width, uint32_t height) {
    for (auto& t : hud_targets_) {
      if (!EnsureTarget(t, width, height, VK_FORMAT_R8G8B8A8_UNORM)) {
        return false;
      }
    }
    return true;
  }

  void DestroyTargets() {
    auto dev = reinterpret_cast<VkDevice>(vk_info_.device);
    if (!dev) return;
    for (auto& t : targets_) {
      if (t.view && vk_destroy_view_) vk_destroy_view_(dev, t.view, nullptr);
      if (t.image && vk_destroy_image_) vk_destroy_image_(dev, t.image, nullptr);
      if (t.memory && vk_free_mem_) vk_free_mem_(dev, t.memory, nullptr);
      t = {};
    }
    for (auto& t : hud_targets_) {
      if (t.view && vk_destroy_view_) vk_destroy_view_(dev, t.view, nullptr);
      if (t.image && vk_destroy_image_) vk_destroy_image_(dev, t.image, nullptr);
      if (t.memory && vk_free_mem_) vk_free_mem_(dev, t.memory, nullptr);
      t = {};
    }
  }

  bool OnPrepareSwap(const rex::system::NativePreSwapRequest& req,
                     rex::system::NativePreSwapResult& out) {
    const uint32_t cap_st = dual_cap_state_.load(std::memory_order_acquire);
    const bool parity_force = ShouldForceLockstepForParity(req.frame_sequence);
    const bool renderer_native = (REXCVAR_GET(crimson_native_renderer) == "native");
    const uint32_t cfg_cmp = REXCVAR_GET(crimson_native_renderer_compare);
    if (!renderer_native && cfg_cmp == 0u && cap_st == 0u && !parity_force) return false;
    if (!init_started_.load(std::memory_order_acquire)) StartInitAsync();
    if (!renderer_ready_.load(std::memory_order_acquire)) {
      const bool wait_stage5 =
          renderer_native && (REXCVAR_GET(crimson_native_renderer_bypass_stage) >= 5u) &&
          (cfg_cmp == 0u) && (cap_st == 0u) && !parity_force;
      if (wait_stage5 && !shutting_down_.load(std::memory_order_acquire)) {
        const uint64_t t_wait0 = SteadyNowNs();
        while (!renderer_ready_.load(std::memory_order_acquire) &&
               !shutting_down_.load(std::memory_order_acquire) &&
               (SteadyNowNs() - t_wait0) < 15'000'000'000ull) {
          std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
      }
      if (!renderer_ready_.load(std::memory_order_acquire)) return false;
    }

    uint32_t compare_mode = cfg_cmp;
    if (cap_st == 1u) {
      if (dual_cap_warmup_left_ > 1u) {
        --dual_cap_warmup_left_;
        return false;
      }
      if (dual_cap_warmup_left_ == 1u) {
        --dual_cap_warmup_left_;
        compare_mode = 3u;
      } else {
        compare_mode = 3u;
        dual_cap_target_seq_.store(req.frame_sequence, std::memory_order_release);
        dual_cap_state_.store(2u, std::memory_order_release);
      }
    } else if (cap_st >= 2u || parity_force) {
      if (compare_mode == 0u) compare_mode = 3u;
    }

    SceneSnapshot snap{};
    bool found = false;
    {
      std::lock_guard rl(ring_mutex_);
      const uint64_t latest = latest_ring_seq_.load(std::memory_order_acquire);
      if (latest > 0u) {
        const size_t exact = size_t(req.frame_sequence % kRingSize);
        if (ring_[exact].seq == req.frame_sequence && ring_[exact].valid_3d) {
          snap = ring_[exact];
          found = true;
        } else {
          const size_t newest = size_t(latest % kRingSize);
          if (ring_[newest].valid_3d) {
            snap = ring_[newest];
            found = true;
          }
        }
      }
    }
    const bool ui4_owns_hud =
        (api_.submit_ui4_stream != nullptr) &&
        ui4_bridge::Ui4PassiveBridge::Instance().IsNativeElideEnabled();
    const bool ui4_lockstep = (compare_mode != 0u || cap_st != 0u);
    const bool has_ui4_frame =
        (api_.submit_ui4_stream != nullptr) &&
        ui4_stream_latch_.HasFrame(req.frame_sequence, ui4_lockstep);
    const bool fmv_now = (compare_mode == 0u) && fmv_active_.load(std::memory_order_acquire) &&
                         (api_.fmv_record_frame != nullptr);
    const bool world_switching = world_switch_in_flight_.load(std::memory_order_acquire);
    bool allow_2d_ui4_only = false;
    if (!fmv_now) {
      if (!found || !snap.valid_3d || world_switching) {
        allow_2d_ui4_only = ShouldAllow2dUi4Only(false, ui4_owns_hud, compare_mode,
                                                 api_.submit_ui4_stream != nullptr, has_ui4_frame);
        if (!allow_2d_ui4_only) return false;
      } else if (!snap.world_spec.empty() && api_.set_world) {
        std::string cur_loaded;
        {
          // Sync with ExecuteRecord on the submission worker so at most 1 native frame is
          // in flight across the 3-slot guest output mailbox (avoids mailbox exhaustion and
          // overlapping GPU queue bubbles at 4K).
          std::lock_guard cl(ctx_mutex_);
          cur_loaded = loaded_world_spec_;
        }
        if (snap.world_spec != cur_loaded) {
          RequestAsyncWorldSwitch(snap.world_spec, snap.eye_d[0], snap.eye_d[2], snap.tod_index);
          allow_2d_ui4_only = ShouldAllow2dUi4Only(
              false, ui4_owns_hud, compare_mode, api_.submit_ui4_stream != nullptr, has_ui4_frame);
          if (!allow_2d_ui4_only) return false;
        }
      }
    }

    uint32_t display_w = req.width;
    uint32_t display_h = req.height;
    uint32_t render_w = req.width;
    uint32_t render_h = req.height;
    bool pre_scaled = false;
    if (compare_mode == 0u && cap_st == 0u) {
      const uint32_t cw = REXCVAR_GET(crimson_native_target_width);
      const uint32_t ch = REXCVAR_GET(crimson_native_target_height);
      if (cw >= 320u && ch >= 180u) {
        display_w = cw;
        display_h = ch;
      } else if (req.display_surface_width >= 640u && req.display_surface_height >= 360u) {
        display_w = req.display_surface_width;
        display_h = req.display_surface_height;
      }
      const uint32_t pct = std::clamp(REXCVAR_GET(crimson_native_render_scale_pct), 50u, 200u);
      render_w = std::max(320u, ((display_w * pct) / 100u) & ~1u);
      render_h = std::max(180u, ((display_h * pct) / 100u) & ~1u);
      pre_scaled = (render_w != display_w || render_h != display_h);
    }
    if (!EnsureTargets(render_w, render_h)) return false;

    const uint32_t bypass_stage = REXCVAR_GET(crimson_native_renderer_bypass_stage);
    const bool full_bypass = full_bypass_active_.load(std::memory_order_acquire);
    const uint64_t exit_hold_seq = stage4_exit_hold_seq_.load(std::memory_order_acquire);
    const bool holding_stage4_exit =
        (exit_hold_seq > 0u && req.frame_sequence <= exit_hold_seq + 1u);
    const bool draw_native_hud =
        (allow_2d_ui4_only || fmv_now)
            ? false
            : ShouldDrawNativeHud(compare_mode, cap_st != 0u, bypass_stage, full_bypass,
                                  holding_stage4_exit, snap.pure_driving_stage4, req.has_hud,
                                  snap.hud.enabled != 0u);
    const bool separate_hud_overlay =
        (compare_mode == 0u) && draw_native_hud && !ui4_owns_hud &&
        (api_.record_hud_overlay != nullptr) && pre_scaled && EnsureHudTargets(display_w, display_h);

    const size_t slot = size_t(target_cursor_++ % kTargetCount);
    RecordPayload& payload = payloads_[slot];
    payload = {};
    payload.self = this;
    payload.target = targets_[slot];
    if (separate_hud_overlay) payload.hud_target = hud_targets_[slot];
    payload.snap = allow_2d_ui4_only ? SceneSnapshot{} : snap;
    if (allow_2d_ui4_only) payload.snap.seq = req.frame_sequence;
    payload.draw_native_hud = draw_native_hud;
    payload.separate_hud_overlay = separate_hud_overlay;
    payload.allow_2d_ui4_only = allow_2d_ui4_only;
    payload.ui4_owns_hud = ui4_owns_hud;
    payload.ui4_lockstep_exact = ui4_lockstep;
    payload.is_fmv = fmv_now;
    payload.want_motion = ShouldRequestNativeMotionVectors(req.want_motion_vectors,
                                                           allow_2d_ui4_only, fmv_now,
                                                           compare_mode);
    payload.ui4_frame_seq = req.frame_sequence;
    payload.compare_mode = compare_mode;
    payload.jitter_x = req.jitter_x;
    payload.jitter_y = req.jitter_y;
    crimson::head_tracking::Update();
    if (compare_mode == 0u && !allow_2d_ui4_only && !fmv_now && payload.snap.has_guest_vp) {
      const bool loading_now = crimson::guest_native::IsLoadingScreenActive();
      const bool hor_plus_on = REXCVAR_GET(crimson_shift_hor_plus) && !loading_now;
      const double target_aspect =
          (render_h > 0u) ? (double(render_w) / double(render_h)) : (16.0 / 9.0);
      const bool non_16_9 = hor_plus_on && std::fabs(target_aspect - (16.0 / 9.0)) > 0.02;
      const bool ht_active = (payload.snap.camera_mode == 1u) && REXCVAR_GET(head_tracking);
      if (non_16_9 || ht_active) {
        const float eff_fov_y = non_16_9
            ? crimson::guest_native::ComputeHorPlusFovY(payload.snap.fov_y, render_w, render_h,
                                                        true, false)
            : 0.0f;
        const crimson::head_tracking::Pose ht_pose = crimson::head_tracking::Current();
        const bool neg_z = REXCVAR_GET(crimson_native_negate_world_z);
        (void)BuildVulkanVpFromGuestView(
            payload.snap.guest_view, payload.snap.guest_proj, neg_z, payload.snap.view_proj_d,
            payload.snap.eye_d, payload.snap.fov_y, payload.snap.near_plane,
            payload.snap.far_plane, payload.snap.proj00, payload.snap.proj11, eff_fov_y,
            non_16_9 ? target_aspect : 0.0, ht_active ? &ht_pose : nullptr);
      }
    }
    const double dx = snap.eye_d[0] - prev_eye_d_[0];
    const double dy = snap.eye_d[1] - prev_eye_d_[1];
    const double dz = snap.eye_d[2] - prev_eye_d_[2];
    const double d2 = dx * dx + dy * dy + dz * dz;
    payload.camera_cut = !has_prev_eye_ || d2 > 100.0 || snap.is_showroom != prev_showroom_;
    payload.exposure_reset =
        !has_prev_eye_ || d2 > 10000.0 || snap.is_showroom != prev_showroom_;
    prev_eye_d_[0] = snap.eye_d[0];
    prev_eye_d_[1] = snap.eye_d[1];
    prev_eye_d_[2] = snap.eye_d[2];
    prev_showroom_ = snap.is_showroom;
    has_prev_eye_ = true;

    out = {};
    out.active = true;
    out.record_callback = &RecordCallbackThunk;
    out.record_user = &payload;
    out.color_image = reinterpret_cast<uint64_t>(targets_[slot].image);
    out.color_view = reinterpret_cast<uint64_t>(targets_[slot].view);
    out.render_width = render_w;
    out.render_height = render_h;
    out.display_width = display_w;
    out.display_height = display_h;
    out.pre_scaled_render = pre_scaled;
    out.adapted_luminance = last_adapted_lum_.load(std::memory_order_relaxed);
    out.near_plane = payload.snap.near_plane;
    out.far_plane = payload.snap.far_plane;
    out.fov_y = payload.snap.fov_y;
    out.jitter_x = req.jitter_x;
    out.jitter_y = req.jitter_y;
    out.cut = payload.camera_cut;
    out.compare_mode = compare_mode;
    out.compare_split = float(REXCVAR_GET(crimson_native_renderer_compare_split));
    out.suppress_swap_post_aa = req.want_motion_vectors;
    const uint64_t dv = last_depth_view_.load(std::memory_order_acquire);
    const uint64_t mv = last_motion_view_.load(std::memory_order_acquire);
    const uint32_t dw = last_depth_w_.load(std::memory_order_acquire);
    const uint32_t dh = last_depth_h_.load(std::memory_order_acquire);
    if (ShouldExportNativeMotionViews(compare_mode, req.want_motion_vectors, render_w, render_h,
                                      dw, dh, dv, mv)) {
      out.depth_view = dv;
      out.motion_view = mv;
    }
    out.skip_hud_composite = ComputeSkipHudComposite(
        compare_mode, debug_overlay_visible_.load(std::memory_order_relaxed), draw_native_hud,
        separate_hud_overlay, ui4_owns_hud || allow_2d_ui4_only || fmv_now);
    out.native_hud_view =
        separate_hud_overlay ? reinterpret_cast<uint64_t>(hud_targets_[slot].view) : 0u;

    if (IsParityBundleConfigured() || IsParityTraceEnabled()) {
      std::lock_guard plk(parity_snap_mutex_);
      last_parity_snap_ = snap;
      last_parity_compare_mode_ = compare_mode;
      last_parity_render_w_ = render_w;
      last_parity_render_h_ = render_h;
      last_parity_seq_ = req.frame_sequence;
      has_last_parity_snap_ = true;
    }
    return true;
  }

  void ExecuteRecord(void* vk_cmd, const RecordPayload& p) {
    if (world_switch_in_flight_.load(std::memory_order_acquire) && !p.allow_2d_ui4_only) return;
    const uint64_t t_mtx0 = SteadyNowNs();
    std::unique_lock<std::mutex> cl(ctx_mutex_, std::defer_lock);
    if (world_switch_in_flight_.load(std::memory_order_acquire)) {
      if (!cl.try_lock()) return;
    } else {
      cl.lock();
    }
    const float mutex_wait_ms = float(double(SteadyNowNs() - t_mtx0) * 1e-6);
    if (!ctx_ || !api_.record_frame) return;

    if (p.is_fmv && api_.fmv_record_frame) {
      uint8_t fin = 0u;
      if (api_.fmv_update) {
        (void)api_.fmv_update(ctx_, double(std::max(p.snap.dt_sec, 1.0f / 60.0f)), 0u, &fin);
        if (fin != 0u) {
          fmv_finished_.store(true, std::memory_order_release);
          fmv_active_.store(false, std::memory_order_release);
        }
      }
      ShiftRenderTargetDesc ftd{};
      ftd.cmd = vk_cmd;
      ftd.color_image = reinterpret_cast<ShiftVkObject>(p.target.image);
      ftd.color_view = reinterpret_cast<ShiftVkObject>(p.target.view);
      ftd.color_format = uint32_t(VK_FORMAT_A2B10G10R10_UNORM_PACK32);
      ftd.color_final_layout = uint32_t(VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
      ftd.width = p.target.width;
      ftd.height = p.target.height;
      char ferr[256]{};
      if (api_.fmv_record_frame(ctx_, &ftd, ferr, sizeof(ferr)) != 0) {
        REXLOG_WARN("ForzaTech FM4 shift_fmv_record_frame failed: {}", ferr);
      }
      return;
    }

    if (world_switch_in_flight_.load(std::memory_order_acquire) && !p.allow_2d_ui4_only) return;

    if (p.exposure_reset && api_.reset_auto_exposure) {
      api_.reset_auto_exposure(ctx_);
    }

    // Wave 5A: 300 ms debounced live graphics preset updates (prevents F6 rapid-click freezes).
    if (api_.set_graphics) {
      const ShiftNativeGraphicsDesc gfx = BuildGraphicsDesc();
      fm4_promotion::GraphicsPresetKey desired{};
      desired.quality_preset = gfx.quality_preset;
      desired.msaa = gfx.msaa;
      desired.shadow_size = gfx.shadow_size;
      desired.shadow_cascades = gfx.shadow_cascades;
      desired.anisotropy = gfx.anisotropy;
      desired.strict_retail = IsParityStrictRetailEnabled();
      desired.abi30_extra_hash = HashAbi30ExtraFields(gfx);
      if (preset_debounce_.PollShouldApply(desired, SteadyNowNs())) {
        char gerr[256]{};
        if (api_.set_graphics(ctx_, &gfx, gerr, sizeof(gerr)) == 0) {
          REXLOG_INFO("FM4 M8 debounced set_graphics applied (preset={}, msaa={}x, shadow={}, "
                      "aniso={:.0f})",
                      unsigned(gfx.quality_preset), unsigned(gfx.msaa), gfx.shadow_size,
                      gfx.anisotropy);
        } else {
          REXLOG_WARN("FM4 M8 debounced set_graphics failed: {}", gerr);
        }
      }
    }

    // M4: Prewarm ONLY the player car during loading (shift_render_prewarm_car uses
    // for_player=true LOD0!), and budget vinyl livery sync to 1 car/frame.
    const uint64_t t_liv0 = SteadyNowNs();
    auto* ks = rex::system::kernel_state();
    auto* mem = ks ? ks->memory() : nullptr;
    if (mem && !p.snap.extracted_cars.empty()) {
      if (api_.prewarm_car) {
        for (const auto& ec : p.snap.extracted_cars) {
          const uint64_t sid = ec.state.stable_id;
          if (ec.state.is_player != 0u && sid != 0u && ec.state.media_name[0] != '\0' &&
              prewarmed_cars_.insert(sid).second) {
            (void)api_.prewarm_car(ctx_, ec.state.car_id, ec.state.media_name, sid);
          }
        }
      }
      const uint64_t bake_gen = g_livery_bake_gen.load(std::memory_order_acquire);
      const uint32_t gframe = ++gauge_frame_counter_;
      uint32_t liveries_uploaded_this_frame = 0u;
      for (const auto& ec : p.snap.extracted_cars) {
        const uint64_t sid = ec.state.stable_id;
        if (api_.has_car_asset && api_.has_car_asset(ctx_, sid) != 1) continue;

        if (ec.livery_tex.valid && api_.set_car_livery_blocks &&
            liveries_uploaded_this_frame < 1u) {
          const LiveryCacheKey key{ec.livery_tex.phys_addr, ec.livery_tex.width,
                                   ec.livery_tex.height, ec.livery_tex.data_format, bake_gen};
          auto it = livery_cache_.find(sid);
          if (it == livery_cache_.end() || !(it->second == key)) {
            const uint64_t phys = ec.livery_tex.phys_addr;
            if (phys > 0u && phys < 0x20000000ull) {
              const auto* pbytes = mem->TranslatePhysical<const uint8_t*>(uint32_t(phys));
              const size_t avail = size_t(0x20000000ull - phys);
              uint32_t vk_fmt = 0u;
              if (pbytes && fm4_cars::UntileXenosTextureBlocks(pbytes, avail, ec.livery_tex,
                                                               tex_scratch_, vk_fmt)) {
                char lerr[128]{};
                if (api_.set_car_livery_blocks(ctx_, sid, tex_scratch_.data(), tex_scratch_.size(),
                                               ec.livery_tex.width, ec.livery_tex.height, vk_fmt,
                                               lerr, sizeof(lerr)) == 0) {
                  livery_cache_[sid] = key;
                  ++liveries_uploaded_this_frame;
                }
              }
            }
          }
        }

        // In Stage 5 Zero-Xenos, Xenos performs 0 draws/resolves and native UI4 renders
        // the digital gauge RTT directly on Vulkan — skip dead Xenos gauge texture untile
        // & synchronous Vulkan upload (saves ~6 ms/frame in cockpit!).
        const bool stage5_native_gauge = IsStage5ZeroXenosActive();
        const bool want_gauge = !stage5_native_gauge && ec.gauge_tex.valid &&
                                api_.set_car_digital_gauge_blocks &&
                                (ec.state.is_cockpit_view != 0u || ec.state.prefer_slod != 0u ||
                                 (ec.state.is_player != 0u && (gframe % 4u) == 0u));
        if (want_gauge) {
          const uint64_t phys = ec.gauge_tex.phys_addr;
          if (phys > 0u && phys < 0x20000000ull) {
            const auto* pbytes = mem->TranslatePhysical<const uint8_t*>(uint32_t(phys));
            const size_t avail = size_t(0x20000000ull - phys);
            uint32_t vk_fmt = 0u;
            if (pbytes && fm4_cars::UntileXenosTextureBlocks(pbytes, avail, ec.gauge_tex,
                                                             tex_scratch_, vk_fmt)) {
              char gerr[128]{};
              (void)api_.set_car_digital_gauge_blocks(
                  ctx_, sid, tex_scratch_.data(), tex_scratch_.size(), ec.gauge_tex.width,
                  ec.gauge_tex.height, vk_fmt, gerr, sizeof(gerr));
            }
          }
        }

        if (ec.has_damage && api_.set_car_damage_ex) {
          auto dit = damage_cache_.find(sid);
          const bool changed =
              dit == damage_cache_.end() ||
              std::memcmp(&dit->second, &ec.damage, sizeof(ShiftCarDamageDesc)) != 0;
          if (changed) {
            api_.set_car_damage_ex(ctx_, sid, &ec.damage);
            damage_cache_[sid] = ec.damage;
          }
        }
      }
    }

    const float livery_sync_ms = float(double(SteadyNowNs() - t_liv0) * 1e-6);

    ShiftFrameDesc fd{};
    fd.frame_seq = p.snap.seq;
    std::memcpy(fd.view_proj_d, p.snap.view_proj_d, sizeof(fd.view_proj_d));
    std::memcpy(fd.eye_d, p.snap.eye_d, sizeof(fd.eye_d));
    fd.near_plane = p.snap.near_plane;
    fd.far_plane = p.snap.far_plane;
    fd.proj00 = p.snap.proj00;
    fd.proj11 = p.snap.proj11;
    if (p.target.width > 0u && p.target.height > 0u) {
      fd.jitter_uv_x = p.jitter_x / float(p.target.width);
      fd.jitter_uv_y = p.jitter_y / float(p.target.height);
    }
    fd.time_of_day_sec = p.snap.time_of_day_sec;
    fd.tod_index = p.snap.tod_index;
    fd.real_time_sec = p.snap.real_time_sec;
    fd.dt_sec = p.snap.dt_sec;
    fd.is_paused = p.snap.is_paused ? 1u : 0u;
    fd.is_showroom = p.snap.is_showroom ? 1u : 0u;
    fd.track_id = p.snap.track_id;
    fd.game_mode = p.snap.game_mode;
    fd.camera_mode = p.snap.camera_mode;
    fd.gameplay_phase = p.snap.is_showroom ? SHIFT_GAMEPLAY_PHASE_SHOWROOM
                                           : SHIFT_GAMEPLAY_PHASE_RACING;
    fd.is_rewinding = p.snap.is_rewinding ? 1u : 0u;
    fd.race_started = p.snap.race_started ? 1u : 0u;
    fd.want_motion_vectors = p.want_motion ? 1u : 0u;
    fd.frame_flags = p.snap.frame_flags;
    if (p.camera_cut) fd.post_fx_flags |= SHIFT_POST_FX_CAMERA_CUT;
    const bool hide_race_hud = crimson::hud::IsHidden() && !p.allow_2d_ui4_only &&
                               p.compare_mode == 0u && !p.snap.is_paused && !p.snap.is_showroom;

    if (p.snap.auth_lighting.valid) {
      fd.auth_lighting = &p.snap.auth_lighting;
    }
    if ((p.snap.frame_flags & SHIFT_FRAME_FLAG_AUTH_WORLD_OIDS) != 0u) {
      fd.hidden_world_oid_count = static_cast<uint32_t>(p.snap.hidden_world_oids.size());
      fd.hidden_world_oids =
          p.snap.hidden_world_oids.empty() ? nullptr : p.snap.hidden_world_oids.data();
      fd.hidden_world_oids_hash = p.snap.hidden_world_oids_hash;
    }
    if (p.snap.guest_smashables_authoritative) {
      fd.guest_smashables_authoritative = 1u;
      fd.smashable_body_count = static_cast<uint32_t>(p.snap.smashable_bodies.size());
      fd.smashable_bodies =
          p.snap.smashable_bodies.empty() ? nullptr : p.snap.smashable_bodies.data();
    }
    if (!p.snap.driving_line_vertices.empty()) {
      fd.driving_line_vertex_count = static_cast<uint32_t>(p.snap.driving_line_vertices.size());
      fd.driving_line_vertices = p.snap.driving_line_vertices.data();
    }
    std::vector<ShiftCarState> paced_cars;
    if (!p.snap.cars.empty()) {
      if (api_.has_car_asset && p.snap.cars.size() > 1u && !p.snap.is_showroom) {
        // Pace un-resident car uploads to at most 1 new car in-flight at a time so
        // shift-engine's drain_one_baked_car() (max_drain=4) never stacks 4 car GPU
        // uploads into a single >100 ms hitch on race start.
        paced_cars.reserve(p.snap.cars.size());
        uint32_t pending_unloaded = 0u;
        for (const auto& cs : p.snap.cars) {
          const bool resident = (api_.has_car_asset(ctx_, cs.stable_id) == 1);
          if (resident || cs.is_player != 0u) {
            paced_cars.push_back(cs);
            if (!resident) ++pending_unloaded;
          } else if (pending_unloaded < 1u) {
            paced_cars.push_back(cs);
            ++pending_unloaded;
          }
        }
        fd.car_count = static_cast<uint32_t>(paced_cars.size());
        fd.cars = paced_cars.data();
      } else {
        fd.car_count = static_cast<uint32_t>(p.snap.cars.size());
        fd.cars = p.snap.cars.data();
      }
    }
    if (!p.snap.anim_bones.empty()) {
      fd.anim_bone_count = static_cast<uint32_t>(p.snap.anim_bones.size());
      fd.anim_bones = p.snap.anim_bones.data();
    }
    if (p.snap.rearview_mirror_enabled) {
      fd.rearview_mirror_enabled = 1u;
      std::memcpy(fd.mirror_vp, p.snap.mirror_vp, sizeof(fd.mirror_vp));
      std::memcpy(fd.mirror_eye, p.snap.mirror_eye, sizeof(fd.mirror_eye));
    }
    if ((p.snap.frame_flags & SHIFT_FRAME_FLAG_AUTH_CROWDS) != 0u) {
      fd.crowd_spectator_count = static_cast<uint32_t>(p.snap.crowd_spectators.size());
      fd.crowd_spectators =
          p.snap.crowd_spectators.empty() ? nullptr : p.snap.crowd_spectators.data();
      fd.crowd_layout_hash = p.snap.crowd_layout_hash;
    }
    if ((p.snap.frame_flags & SHIFT_FRAME_FLAG_AUTH_SKIDMARKS) != 0u) {
      fd.skid_quad_count = static_cast<uint32_t>(p.snap.skid_quads.size());
      fd.skid_quads = p.snap.skid_quads.empty() ? nullptr : p.snap.skid_quads.data();
      fd.skid_layout_hash = p.snap.skid_layout_hash;
    }
    if ((p.snap.frame_flags & SHIFT_FRAME_FLAG_AUTH_PARTICLES) != 0u) {
      fd.particle_emitter_count = static_cast<uint32_t>(p.snap.particle_emitters.size());
      fd.particle_emitters =
          p.snap.particle_emitters.empty() ? nullptr : p.snap.particle_emitters.data();
      fd.particle_count = static_cast<uint32_t>(p.snap.particles.size());
      fd.particles = p.snap.particles.empty() ? nullptr : p.snap.particles.data();
      fd.particle_layout_hash = p.snap.particle_layout_hash;
    }
    if ((p.snap.frame_flags & SHIFT_FRAME_FLAG_AUTH_ANIM_PGEO) != 0u) {
      fd.animated_object_count = static_cast<uint32_t>(p.snap.animated_objects.size());
      fd.animated_objects =
          p.snap.animated_objects.empty() ? nullptr : p.snap.animated_objects.data();
    }
    ShiftDrivingHudState hud_copy = p.snap.hud;
    hud_copy.blip_count = static_cast<uint32_t>(p.snap.hud_blips.size());
    hud_copy.blips = p.snap.hud_blips.empty() ? nullptr : p.snap.hud_blips.data();
    fd.hud_only_diff_mode = ResolveHudOnlyDiffMode(p.compare_mode, p.separate_hud_overlay,
                                                   p.allow_2d_ui4_only, p.ui4_owns_hud);
    if (p.draw_native_hud && !hide_race_hud && hud_copy.enabled != 0u) {
      fd.hud = &hud_copy;
      fd.circuit_hud_ext = &p.snap.circuit_hud_ext;
    }

    // Wave P4: Submit guest-authoritative Anark UI4 command stream (main UI4 + DigitalGauge RTT)
    // latched to the exact VdSwap source-frame ordinal before shift_render_record_frame.
    if (api_.submit_ui4_stream && !hide_race_hud) {
      ShiftUi4FixedFuncCommandStream ui4_copy{};
      std::vector<uint8_t> ui4_bytes_copy;
      const uint64_t max_empty_carry =
          (p.allow_2d_ui4_only && !p.ui4_lockstep_exact)
              ? Ui4StreamLatchRing<ShiftUi4FixedFuncCommandStream>::kMaxLoadingEmptyCarryFrames
              : Ui4StreamLatchRing<ShiftUi4FixedFuncCommandStream>::kMaxFreeRunEmptyCarryFrames;
      if (ui4_stream_latch_.SelectForFrame(p.ui4_frame_seq, p.ui4_lockstep_exact, ui4_copy,
                                           ui4_bytes_copy, max_empty_carry)) {
        char ui4_err[256]{};
        const int32_t u_rc = api_.submit_ui4_stream(ctx_, &ui4_copy, ui4_err, sizeof(ui4_err));
        if (u_rc != 0) {
          REXLOG_WARN("ForzaTech FM4 shift_render_submit_ui4_stream failed (rc={}): {}", u_rc,
                      ui4_err);
        }
      }
    }

    ShiftRenderTargetDesc td{};
    td.cmd = vk_cmd;
    td.color_image = reinterpret_cast<ShiftVkObject>(p.target.image);
    td.color_view = reinterpret_cast<ShiftVkObject>(p.target.view);
    td.color_format = uint32_t(VK_FORMAT_A2B10G10R10_UNORM_PACK32);
    td.color_final_layout = uint32_t(VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    td.width = p.target.width;
    td.height = p.target.height;

    ShiftRenderFrameOutput info{};
    char err[256]{};
    if (api_.record_frame(ctx_, &fd, &td, &info, err, sizeof(err)) != 0) {
      REXLOG_WARN("ForzaTech FM4 record_frame failed: {}", err);
    } else {
      if (err[0] != '\0') {
        REXLOG_WARN("ForzaTech FM4 slow record_frame (frame={}): {} (tot={:.2f} vk={:.2f} wl={:.2f} tod={:.2f} car={:.2f})",
                    p.snap.seq, err, info.cpu_ms.total_ms, info.cpu_ms.vk_record_ms,
                    info.cpu_ms.world_life_ms, info.cpu_ms.tod_lut_ms, info.cpu_ms.car_drain_ms);
      }
      if (info.depth_view != 0u && info.motion_view != 0u) {
        last_depth_w_.store(info.depth_width ? info.depth_width : p.target.width,
                            std::memory_order_release);
        last_depth_h_.store(info.depth_height ? info.depth_height : p.target.height,
                            std::memory_order_release);
        last_depth_view_.store(info.depth_view, std::memory_order_release);
        last_motion_view_.store(info.motion_view, std::memory_order_release);
      } else {
        last_depth_view_.store(0u, std::memory_order_relaxed);
        last_motion_view_.store(0u, std::memory_order_relaxed);
      }
      if (info.adapted_luminance > 0.0f) {
        last_adapted_lum_.store(info.adapted_luminance, std::memory_order_relaxed);
      }
      crimson::diagnostics::NativeRecordSample nsample{};
      nsample.frame_seq = p.snap.seq;
      nsample.mutex_wait_ms = mutex_wait_ms;
      nsample.livery_sync_ms = livery_sync_ms;
      nsample.tod_lut_ms = info.cpu_ms.tod_lut_ms;
      nsample.stream_poll_ms = info.cpu_ms.stream_poll_ms;
      nsample.car_drain_ms = info.cpu_ms.car_drain_ms;
      nsample.world_life_ms = info.cpu_ms.world_life_ms;
      nsample.hud_build_ms = info.cpu_ms.hud_build_ms;
      nsample.vk_record_ms = info.cpu_ms.vk_record_ms;
      nsample.total_native_cpu_ms = info.cpu_ms.total_ms;
      nsample.native_gpu_ms = info.gpu_frame_ms;
      nsample.gpu_pass_count = std::min<uint32_t>(info.gpu_pass_count, 16u);
      for (uint32_t pi = 0u; pi < nsample.gpu_pass_count; ++pi) {
        std::snprintf(nsample.gpu_passes[pi].name, sizeof(nsample.gpu_passes[pi].name), "%s",
                      info.gpu_passes[pi].name);
        nsample.gpu_passes[pi].gpu_ms = info.gpu_passes[pi].gpu_ms;
      }
      crimson::diagnostics::RecordNativeRenderSample(nsample);

      // Populate live DualCaptureMeta whenever an F12 lockstep pair is being captured.
      if (dual_cap_state_.load(std::memory_order_acquire) != 0u) {
        DualCaptureMeta dm{};
        dm.valid = true;
        dm.frame_seq = p.snap.seq;
        dm.track_id = p.snap.track_id;
        dm.game_mode = p.snap.game_mode;
        dm.camera_mode = p.snap.camera_mode;
        dm.width = p.target.width;
        dm.height = p.target.height;
        dm.time_of_day_sec = p.snap.time_of_day_sec;
        dm.adapted_luminance = last_adapted_lum_.load(std::memory_order_relaxed);
        dm.gpu_frame_ms = info.gpu_frame_ms;
        dm.is_paused = p.snap.is_paused;
        dm.is_showroom = p.snap.is_showroom;
        std::memcpy(dm.eye_world, p.snap.eye_d, sizeof(dm.eye_world));
        std::snprintf(dm.world_name, sizeof(dm.world_name), "%s", p.snap.world_spec.c_str());
        std::snprintf(dm.prior_renderer, sizeof(dm.prior_renderer), "%s",
                      REXCVAR_GET(crimson_native_renderer).c_str());
        if (!p.snap.cars.empty()) {
          dm.car_id = static_cast<uint32_t>(p.snap.cars[0].car_id);
          std::snprintf(dm.car_media_name, sizeof(dm.car_media_name), "%s",
                        p.snap.cars[0].media_name);
          std::memcpy(dm.car_world, p.snap.cars[0].position, sizeof(dm.car_world));
        }
        if (api_.get_debug_stats) {
          ShiftRenderDebugStats st{};
          if (api_.get_debug_stats(ctx_, &st) == 0) {
            dm.resident_draws = st.resident_draws;
            dm.draws_drawn = st.draws_drawn;
            dm.draws_culled = st.draws_culled;
            dm.hiz_culled = st.hiz_culled;
            dm.shadow_draws = st.shadow_draws;
            dm.world_chunks = st.world_chunks;
            dm.world_tex_count = st.world_tex_count;
            dm.upload_queue = st.upload_queue;
            dm.loaded_cars = st.loaded_cars;
            dm.car_procedural_fallbacks = st.car_procedural_fallbacks;
            dm.msaa = st.msaa;
            dm.vram_used_bytes = st.vram_used_bytes;
            dm.vram_budget_bytes = st.vram_budget_bytes;
            if (dm.gpu_frame_ms <= 0.0f) dm.gpu_frame_ms = st.gpu_frame_ms;
            std::snprintf(dm.device_name, sizeof(dm.device_name), "%s", st.device_name);
          }
        }
        std::lock_guard dlk(dual_cap_mutex_);
        dual_cap_meta_ = dm;
      }
    }

    if (p.separate_hud_overlay && p.draw_native_hud && api_.record_hud_overlay &&
        p.hud_target.image != VK_NULL_HANDLE && p.hud_target.view != VK_NULL_HANDLE) {
      ShiftFrameDesc hud_fd = fd;
      hud_fd.hud_only_diff_mode = 0u;
      ShiftRenderTargetDesc htd{};
      htd.cmd = vk_cmd;
      htd.color_image = reinterpret_cast<ShiftVkObject>(p.hud_target.image);
      htd.color_view = reinterpret_cast<ShiftVkObject>(p.hud_target.view);
      htd.color_format = uint32_t(p.hud_target.format);
      htd.color_final_layout = uint32_t(VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
      htd.width = p.hud_target.width;
      htd.height = p.hud_target.height;
      char herr[256]{};
      if (api_.record_hud_overlay(ctx_, &hud_fd, &htd, herr, sizeof(herr)) != 0) {
        REXLOG_WARN("ForzaTech FM4 record_hud_overlay failed: {}", herr);
      }
    }
  }

  void OnFinishSwap(uint64_t seq) {
    if (dual_cap_state_.load(std::memory_order_acquire) == 2u &&
        seq >= dual_cap_target_seq_.load(std::memory_order_acquire)) {
      dual_cap_state_.store(3u, std::memory_order_release);
      dual_cap_cv_.notify_all();
    }
    if ((IsParityBundleConfigured() || IsParityTraceEnabled()) &&
        !shutting_down_.load(std::memory_order_acquire)) {
      std::filesystem::path bundle_dir;
      std::string bundle_label;
      const bool want_bundle =
          IsParityBundleConfigured() && ConsumePendingBundleDir(seq, bundle_dir, bundle_label);
      const bool want_trace = IsParityTraceEnabled();
      if (want_bundle || want_trace) {
        SceneSnapshot snap_copy{};
        uint32_t cmp_mode = 0u, rw = 0u, rh = 0u;
        bool has_snap = false;
        {
          std::lock_guard plk(parity_snap_mutex_);
          if (has_last_parity_snap_ && (last_parity_seq_ == seq || want_bundle)) {
            snap_copy = last_parity_snap_;
            cmp_mode = last_parity_compare_mode_;
            rw = last_parity_render_w_;
            rh = last_parity_render_h_;
            has_snap = true;
          }
        }
        if (has_snap && snap_copy.valid_3d) {
          GuestParityBundleInput gin{};
          gin.frame_seq = seq;
          gin.track_id = snap_copy.track_id;
          gin.tod_index = snap_copy.tod_index;
          gin.game_mode = snap_copy.game_mode;
          gin.camera_mode = snap_copy.camera_mode;
          gin.frame_flags = snap_copy.frame_flags;
          gin.compare_mode = cmp_mode;
          gin.render_w = rw;
          gin.render_h = rh;
          gin.valid_3d = snap_copy.valid_3d;
          gin.is_paused = snap_copy.is_paused;
          gin.is_rewinding = snap_copy.is_rewinding;
          gin.is_showroom = snap_copy.is_showroom;
          gin.race_started = snap_copy.race_started;
          gin.pure_driving_stage4 = snap_copy.pure_driving_stage4;
          gin.hud = snap_copy.hud;
          gin.hud.blip_count = static_cast<uint32_t>(snap_copy.hud_blips.size());
          gin.hud.blips = snap_copy.hud_blips.empty() ? nullptr : snap_copy.hud_blips.data();
          gin.circuit_hud_ext = snap_copy.circuit_hud_ext;
          gin.time_of_day_sec = snap_copy.time_of_day_sec;
          gin.real_time_sec = snap_copy.real_time_sec;
          gin.near_plane = snap_copy.near_plane;
          gin.far_plane = snap_copy.far_plane;
          gin.fov_y = snap_copy.fov_y;
          gin.proj00 = snap_copy.proj00;
          gin.proj11 = snap_copy.proj11;
          std::memcpy(gin.view_proj_d, snap_copy.view_proj_d, sizeof(gin.view_proj_d));
          std::memcpy(gin.eye_d, snap_copy.eye_d, sizeof(gin.eye_d));
          gin.auth_lighting = snap_copy.auth_lighting;
          std::memcpy(gin.auth_c222_sky_scale, snap_copy.auth_c222_sky_scale,
                      sizeof(gin.auth_c222_sky_scale));
          std::memcpy(gin.auth_c223_road_spec, snap_copy.auth_c223_road_spec,
                      sizeof(gin.auth_c223_road_spec));
          std::memcpy(gin.auth_c247_dark_color, snap_copy.auth_c247_dark_color,
                      sizeof(gin.auth_c247_dark_color));
          std::memcpy(gin.auth_track_lightmap_params, snap_copy.auth_track_lightmap_params,
                      sizeof(gin.auth_track_lightmap_params));
          gin.auth_has_extended = snap_copy.auth_has_extended;
          gin.driving_line_vertex_count =
              static_cast<uint32_t>(snap_copy.driving_line_vertices.size());
          gin.car_count = static_cast<uint32_t>(snap_copy.cars.size());
          gin.cars = snap_copy.cars.empty() ? nullptr : snap_copy.cars.data();
          gin.anim_bone_count = static_cast<uint32_t>(snap_copy.anim_bones.size());
          gin.animated_object_count = static_cast<uint32_t>(snap_copy.animated_objects.size());
          gin.animated_objects =
              snap_copy.animated_objects.empty() ? nullptr : snap_copy.animated_objects.data();
          gin.crowd_spectator_count = static_cast<uint32_t>(snap_copy.crowd_spectators.size());
          gin.crowd_layout_hash = snap_copy.crowd_layout_hash;
          gin.skid_quad_count = static_cast<uint32_t>(snap_copy.skid_quads.size());
          gin.skid_layout_hash = snap_copy.skid_layout_hash;
          gin.particle_emitter_count = static_cast<uint32_t>(snap_copy.particle_emitters.size());
          gin.particle_count = static_cast<uint32_t>(snap_copy.particles.size());
          gin.particle_layout_hash = snap_copy.particle_layout_hash;
          gin.smashable_body_count = static_cast<uint32_t>(snap_copy.smashable_bodies.size());
          gin.hidden_world_oid_count = static_cast<uint32_t>(snap_copy.hidden_world_oids.size());
          gin.hidden_world_oids_hash = snap_copy.hidden_world_oids_hash;
          gin.hidden_world_oids =
              snap_copy.hidden_world_oids.empty() ? nullptr : snap_copy.hidden_world_oids.data();
          gin.pvs_total_instances = snap_copy.pvs_total_instances;
          gin.pvs_visible_instances = snap_copy.pvs_visible_instances;
          gin.pvs_disturbed_coll_objs = snap_copy.pvs_disturbed_coll_objs;
          std::memcpy(gin.pvs_active_zones, snap_copy.pvs_active_zones.data(),
                      sizeof(gin.pvs_active_zones));
          gin.world_spec = snap_copy.world_spec;

          if (want_bundle) {
            bool native_ok = false;
            std::string native_err;
            {
              std::lock_guard cl(ctx_mutex_);
              if (ctx_ && api_.dump_frame_manifest) {
                char err[256]{};
                const int32_t rc = api_.dump_frame_manifest(
                    ctx_, bundle_dir.string().c_str(),
                    SHIFT_PARITY_DUMP_MANIFEST | SHIFT_PARITY_DUMP_DEPTH, err, sizeof(err));
                native_ok = (rc == 0);
                if (!native_ok) native_err = err;
              } else {
                native_err = "shift_render_dump_frame_manifest unavailable";
              }
            }
            WriteGuestParityBundleFiles(bundle_dir, bundle_label, gin, native_ok, native_err);
          }
          if (want_trace) {
            ShiftParityManifestSummary sum{};
            bool got_sum = false;
            {
              std::lock_guard cl(ctx_mutex_);
              if (ctx_ && api_.get_parity_summary) {
                got_sum = (api_.get_parity_summary(ctx_, &sum) == 0);
              }
            }
            if (got_sum) AppendTemporalTraceRow(gin, sum);
          }
        }
      }
    }
  }

  std::mutex lifecycle_mutex_;
  rex::system::IGraphicsSystem* graphics_system_ = nullptr;
  MountConfig mount_{};
  bool installed_ = false;
  rex::system::NativeVulkanDeviceInfo vk_info_{};
  std::atomic<bool> have_device_{false};
  std::atomic<bool> shutting_down_{false};
  std::atomic<bool> dll_loaded_{false};
  std::atomic<bool> renderer_ready_{false};

  RenderApi api_{};
  std::atomic<bool> init_started_{false};
  std::thread init_thread_;
  std::atomic<bool> world_switch_in_flight_{false};
  std::thread world_switch_thread_;
  std::mutex ctx_mutex_;
  ShiftRenderContext* ctx_ = nullptr;
  std::string loaded_world_spec_;

  PFN_vkCreateImage vk_create_image_ = nullptr;
  PFN_vkDestroyImage vk_destroy_image_ = nullptr;
  PFN_vkGetImageMemoryRequirements vk_get_mem_reqs_ = nullptr;
  PFN_vkAllocateMemory vk_alloc_mem_ = nullptr;
  PFN_vkFreeMemory vk_free_mem_ = nullptr;
  PFN_vkBindImageMemory vk_bind_mem_ = nullptr;
  PFN_vkCreateImageView vk_create_view_ = nullptr;
  PFN_vkDestroyImageView vk_destroy_view_ = nullptr;
  PFN_vkGetPhysicalDeviceMemoryProperties vk_get_phys_mem_props_ = nullptr;

  std::mutex ring_mutex_;
  SceneSnapshot ring_[kRingSize]{};
  std::atomic<uint64_t> latest_ring_seq_{0u};
  VkColorTarget targets_[kTargetCount]{};
  VkColorTarget hud_targets_[kTargetCount]{};
  RecordPayload payloads_[kTargetCount]{};
  uint64_t target_cursor_ = 0u;
  std::atomic<bool> bypass_active_{false};
  std::atomic<bool> full_bypass_active_{false};
  std::atomic<uint64_t> stage4_exit_hold_seq_{0u};
  uint32_t stage4_stable_frames_ = 0u;
  uint64_t readback_track_gen_ = 0u;
  std::atomic<double> last_capture_ms_{0.0};
  std::atomic<bool> session_recording_enabled_{false};
  uint32_t frames_since_track_load_ = 0u;
  int last_readback_exempt_ = -1;
  uint64_t audio_coll_track_gen_ = 0u;
  crimson::native_audio::fm4_audio::Fm4CollisionLandingTracker audio_coll_tracker_{};
  fm4_promotion::PresetDebounceState preset_debounce_{};

  std::chrono::steady_clock::time_point start_time_{};
  std::chrono::steady_clock::time_point last_time_{};
  bool has_clock_ = false;
  double prev_eye_d_[3]{};
  bool has_prev_eye_ = false;
  bool prev_showroom_ = false;
  std::atomic<float> last_adapted_lum_{0.0f};
  std::atomic<uint64_t> last_depth_view_{0u};
  std::atomic<uint64_t> last_motion_view_{0u};
  std::atomic<uint32_t> last_depth_w_{0u};
  std::atomic<uint32_t> last_depth_h_{0u};

  std::mutex dual_cap_mutex_;
  std::condition_variable dual_cap_cv_;
  std::atomic<uint32_t> dual_cap_state_{0u};
  std::atomic<uint64_t> dual_cap_target_seq_{0u};
  uint32_t dual_cap_warmup_left_ = 0u;
  DualCaptureMeta dual_cap_meta_{};

  struct LiveryCacheKey {
    uint32_t phys_addr = 0u;
    uint32_t width = 0u;
    uint32_t height = 0u;
    uint32_t data_format = 0u;
    uint64_t bake_gen = 0u;
    bool operator==(const LiveryCacheKey& o) const {
      return phys_addr == o.phys_addr && width == o.width && height == o.height &&
             data_format == o.data_format && bake_gen == o.bake_gen;
    }
  };
  std::unordered_map<uint64_t, LiveryCacheKey> livery_cache_;
  std::unordered_map<uint64_t, ShiftCarDamageDesc> damage_cache_;
  std::unordered_set<uint64_t> prewarmed_cars_;
  std::mutex player_car_mutex_;
  int32_t last_player_car_id_ = 0;
  uint64_t last_player_car_sid_ = 0u;
  std::string last_player_car_media_;
  bool skid_cache_valid_ = false;
  uint64_t skid_cache_gen_ = 0u;
  uint32_t skid_cache_vb_ = 0u;
  uint32_t skid_cache_ib_ = 0u;
  uint32_t skid_cache_used_ = 0u;
  uint32_t skid_cache_read_ = 0u;
  uint32_t skid_cache_write_ = 0u;
  bool skid_cache_neg_z_ = false;
  uint64_t skid_cache_last_ns_ = 0u;
  std::vector<ShiftSkidQuadState> skid_cache_quads_;
  uint64_t skid_cache_hash_ = 0u;
  std::vector<uint8_t> tex_scratch_;
  uint32_t gauge_frame_counter_ = 0u;
  Ui4StreamLatchRing<ShiftUi4FixedFuncCommandStream> ui4_stream_latch_{};
  std::atomic<bool> fmv_active_{false};
  std::atomic<bool> fmv_finished_{false};

 public:
  void TriggerCollisionVfx(const double pos[3], const float normal[3], const float vel[3],
                           float rel_speed_mps, bool should_spark, bool glass_shatter) {
    std::lock_guard cl(ctx_mutex_);
    if (ctx_ && api_.trigger_collision_vfx && pos && normal && vel) {
      api_.trigger_collision_vfx(ctx_, pos, normal, vel, rel_speed_mps, should_spark ? 1u : 0u,
                                 glass_shatter ? 1u : 0u);
    }
  }
  void TriggerCollisionVfxEx(const double pos[3], const float normal[3], const float vel[3],
                             float rel_speed_mps, int32_t surface_index, bool is_scrape,
                             bool glass_shatter) {
    std::lock_guard cl(ctx_mutex_);
    if (ctx_ && api_.trigger_collision_vfx_ex && pos && normal && vel) {
      api_.trigger_collision_vfx_ex(ctx_, pos, normal, vel, rel_speed_mps, surface_index,
                                    is_scrape ? 1u : 0u, glass_shatter ? 1u : 0u);
    }
  }
  void TriggerWorldVfx(uint32_t kind, const double pos[3], const float dir[3], float intensity) {
    std::lock_guard cl(ctx_mutex_);
    if (ctx_ && api_.trigger_world_vfx && pos && dir) {
      api_.trigger_world_vfx(ctx_, kind, pos, dir, intensity);
    }
  }
  void TrimCaches() {
    std::lock_guard cl(ctx_mutex_);
    if (ctx_ && api_.trim_caches) {
      api_.trim_caches(ctx_);
    }
  }
  void ResetAutoExposure() {
    std::lock_guard cl(ctx_mutex_);
    if (ctx_ && api_.reset_auto_exposure) {
      api_.reset_auto_exposure(ctx_);
    }
  }

 private:

  std::mutex parity_snap_mutex_;
  SceneSnapshot last_parity_snap_{};
  uint32_t last_parity_compare_mode_ = 0u;
  uint32_t last_parity_render_w_ = 0u;
  uint32_t last_parity_render_h_ = 0u;
  uint64_t last_parity_seq_ = 0u;
  bool has_last_parity_snap_ = false;
};

BridgeImpl g_bridge;

// Poll M3 guest-authoritative PVS, smashables, and driving line on main-camera track render.
void PollM3WorldOidsFromGuest(rex::memory::Memory* mem, uint32_t track_addr, uint64_t seq,
                              const float* ref_eye_pos) {
  if (!mem || !track_addr) return;
  auto rd_u32 = [mem](uint32_t a, uint32_t& v) { return SafeReadGuestU32(mem, a, v); };
  auto rd_u16 = [mem](uint32_t a, uint16_t& v) { return SafeReadGuestU16(mem, a, v); };
  auto rd_u8 = [mem](uint32_t a, uint8_t& v) { return SafeReadGuestU8(mem, a, v); };
  auto rd_f32 = [mem](uint32_t a, float& v) { return SafeReadGuestF32(mem, a, v); };

  fm4_world_oids::Fm4TrackPvsSnapshot pvs{};
  if (fm4_world_oids::ExtractFm4TrackPvsState(track_addr, rd_u32, rd_u16, rd_u8, pvs)) {
    std::string ribbon;
    uint64_t tgen = 0u;
    {
      std::lock_guard olk(g_obs_mutex);
      const std::string new_ribbon = FormatRibbonName(pvs.ribbon_index);
      const bool track_changed =
          (!pvs.track_name.empty() && pvs.track_name != g_observed_track) ||
          new_ribbon != g_observed_ribbon;
      if (track_changed) {
        if (!pvs.track_name.empty()) g_observed_track = pvs.track_name;
        g_observed_ribbon = new_ribbon;
        g_observed_tod_index = pvs.tod_index;
        ++g_observed_track_gen;
        g_auth_lighting_store.ResetForTrackChange(g_observed_track_gen);
        g_world_oids_store.ResetForTrackChange(g_observed_track_gen, g_observed_ribbon);
        g_vfx_registry.ResetForTrackChange(g_observed_track_gen);
      } else if (pvs.tod_index != g_observed_tod_index) {
        g_observed_tod_index = pvs.tod_index;
        g_auth_lighting_store.InvalidateForTodChange(pvs.tod_index);
      }
      ribbon = g_observed_ribbon;
      tgen = g_observed_track_gen;
    }
    g_world_oids_store.PublishPvs(pvs, tgen, ribbon, seq);
    static std::atomic<uint64_t> last_pvs_gen{0u};
    if (last_pvs_gen.exchange(tgen, std::memory_order_relaxed) != tgen) {
      REXLOG_INFO(
          "FM4 M3 PVS published (gen={}, track={}, ribbon={}, tod={}, total_oids={}, vis_oids={}, "
          "hidden_oids={}, active_zones=[{},{},{}])",
          tgen, pvs.track_name, ribbon, pvs.tod_index, pvs.total_fpvs_oids, pvs.visible_oids,
          pvs.pvs_hidden_oids.size(), pvs.active_zones[0], pvs.active_zones[1],
          pvs.active_zones[2]);
    }

    uint32_t race_sess = fm4_cars::ResolveFm4RaceSession(rd_u32);
    if (!race_sess) race_sess = g_race_session_addr.load(std::memory_order_acquire);
    if (race_sess) {
      fm4_world_oids::Fm4CollObjSnapshot coll{};
      if (fm4_world_oids::ExtractFm4WorldCollObjs(
              race_sess, rd_u32, rd_u8, rd_f32, REXCVAR_GET(crimson_native_negate_world_z), coll,
              ref_eye_pos)) {
        g_world_oids_store.PublishCollObjs(coll, tgen, ribbon, seq);
        static std::atomic<uint64_t> last_coll_sig{0u};
        const uint64_t csig = (tgen << 32) ^ (uint64_t(coll.total_coll_objs) << 16) ^
                              (uint64_t(coll.disturbed_coll_objs) << 8) ^
                              uint64_t(coll.bodies.size());
        if ((coll.total_coll_objs > 0u || coll.world_man_count > 0u || coll.game_man_count > 0u ||
             coll.disturbed_coll_objs > 0u) &&
            last_coll_sig.exchange(csig, std::memory_order_relaxed) != csig) {
          REXLOG_INFO(
              "FM4 M3 Smashables published (gen={}, race_sess=0x{:08X}, world_cnt={}, game_cnt={}, "
              "total={}, disturbed={}, smashables={}, disturbed_oids={})",
              tgen, race_sess, coll.world_man_count, coll.game_man_count, coll.total_coll_objs,
              coll.disturbed_coll_objs, coll.bodies.size(), coll.disturbed_oids.size());
        }
      }
    }

    uint32_t raceline_ptr = 0u;
    if (SafeReadGuestU32(mem, fm4_world_oids::kRaceLineSingletonAddr, raceline_ptr) &&
        raceline_ptr != 0u) {
      std::vector<ShiftDrivingLineVertex> dl_verts;
      if (fm4_world_oids::ExtractFm4DrivingLine(
              raceline_ptr, rd_u32, rd_f32, REXCVAR_GET(crimson_native_negate_world_z), dl_verts)) {
        g_world_oids_store.PublishDrivingLine(std::move(dl_verts), tgen, ribbon);
      }
    }
  }
}

#endif  // CRIMSON_SHIFT_HAS_FORZATECH_RENDER

}  // namespace

void Install(rex::system::IGraphicsSystem* graphics_system, const MountConfig& mount) {
#if defined(CRIMSON_SHIFT_HAS_FORZATECH_RENDER) && CRIMSON_SHIFT_HAS_FORZATECH_RENDER
  g_bridge.Install(graphics_system, mount);
#else
  (void)graphics_system;
  (void)mount;
#endif
}

void Uninstall(rex::system::IGraphicsSystem* graphics_system) {
#if defined(CRIMSON_SHIFT_HAS_FORZATECH_RENDER) && CRIMSON_SHIFT_HAS_FORZATECH_RENDER
  g_bridge.Uninstall(graphics_system);
#else
  (void)graphics_system;
#endif
}

// Verified FM4 TU4 DynamicRenderSettings scenario bypass (sub_828F18F0 / 0x82D59FE0):
// EnvMapFrequencyScale (id=29, +336 vtbl 0x8214ECE4, float +340, bitset +36 bit 29)
// SkipShadowMapUnlessCockpit (id=34, +376 vtbl 0x8214EDB4, bool +380, bitset +40 bit 2)
struct Fm4RenderScenarioEntry {
  uint32_t address = 0u;
  bool captured_orig = false;
  float orig_env_scale = 1.0f;
  uint32_t orig_bits0_env = 0u;
  uint8_t orig_skip_shadow = 0u;
  uint32_t orig_bits1_shadow = 0u;
};
std::mutex g_render_scenarios_mutex;
std::vector<Fm4RenderScenarioEntry> g_render_scenarios;
bool g_render_scenarios_bypassed = false;

void RegisterFm4RenderScenario(uint32_t scenario_addr) {
  if (scenario_addr < 0x10000u) return;
  std::lock_guard lk(g_render_scenarios_mutex);
  for (const auto& e : g_render_scenarios) {
    if (e.address == scenario_addr) return;
  }
  if (g_render_scenarios.size() < 256u) {
    Fm4RenderScenarioEntry e{};
    e.address = scenario_addr;
    g_render_scenarios.push_back(e);
  }
}

void ApplyFm4BypassRenderSettings() {
#if defined(CRIMSON_SHIFT_HAS_FORZATECH_RENDER) && CRIMSON_SHIFT_HAS_FORZATECH_RENDER
  const bool want_bypass = ShouldBypassGuest3dDisplayLists();
  std::lock_guard lk(g_render_scenarios_mutex);
  if (want_bypass == g_render_scenarios_bypassed && (!want_bypass || g_render_scenarios.empty())) {
    return;
  }
  auto* ks = rex::system::kernel_state();
  auto* mem = ks ? ks->memory() : nullptr;
  if (!mem) return;
  constexpr uint32_t kEnvOff = 336u;
  constexpr uint32_t kEnvVtbl = 0x8214ECE4u;
  constexpr uint32_t kSkipOff = 376u;
  constexpr uint32_t kSkipVtbl = 0x8214EDB4u;
  constexpr uint32_t kBits0Off = 36u;
  constexpr uint32_t kBits1Off = 40u;
  constexpr uint32_t kEnvBit = (1u << 29);
  constexpr uint32_t kSkipBit = (1u << 2);
  size_t applied = 0u;
  for (auto& e : g_render_scenarios) {
    uint32_t vt_env = 0u, vt_skip = 0u;
    if (!SafeReadGuestU32(mem, e.address + kEnvOff, vt_env) || vt_env != kEnvVtbl) continue;
    if (!SafeReadGuestU32(mem, e.address + kSkipOff, vt_skip) || vt_skip != kSkipVtbl) continue;
    auto* bits0_p = mem->TranslateVirtual<uint32_t*>(e.address + kBits0Off);
    auto* bits1_p = mem->TranslateVirtual<uint32_t*>(e.address + kBits1Off);
    auto* env_p = mem->TranslateVirtual<uint32_t*>(e.address + kEnvOff + 4u);
    auto* skip_p = mem->TranslateVirtual<uint8_t*>(e.address + kSkipOff + 4u);
    if (!bits0_p || !bits1_p || !env_p || !skip_p) continue;
    if (!e.captured_orig) {
      uint32_t raw_env = rex::byte_swap(*env_p);
      std::memcpy(&e.orig_env_scale, &raw_env, sizeof(float));
      e.orig_bits0_env = rex::byte_swap(*bits0_p) & kEnvBit;
      e.orig_skip_shadow = *skip_p;
      e.orig_bits1_shadow = rex::byte_swap(*bits1_p) & kSkipBit;
      e.captured_orig = true;
    }
    if (want_bypass) {
      *env_p = 0u;  // 0.0f disables Xenos dynamic cubemap redraws during Native 3D bypass
      *bits0_p = rex::byte_swap((rex::byte_swap(*bits0_p) & ~kEnvBit) | kEnvBit);
      *skip_p = 1u;  // SkipShadowMapUnlessCockpit = true skips Xenos shadow cascades
      *bits1_p = rex::byte_swap((rex::byte_swap(*bits1_p) & ~kSkipBit) | kSkipBit);
    } else if (e.captured_orig) {
      uint32_t raw_env = 0u;
      std::memcpy(&raw_env, &e.orig_env_scale, sizeof(float));
      *env_p = rex::byte_swap(raw_env);
      *bits0_p = rex::byte_swap((rex::byte_swap(*bits0_p) & ~kEnvBit) | e.orig_bits0_env);
      *skip_p = e.orig_skip_shadow;
      *bits1_p = rex::byte_swap((rex::byte_swap(*bits1_p) & ~kSkipBit) | e.orig_bits1_shadow);
    }
    ++applied;
  }
  if (g_render_scenarios_bypassed != want_bypass && applied > 0u) {
    REXLOG_INFO("FM4 M8 DynamicRenderSettings bypass -> {} ({} scenario(s))",
                want_bypass ? "ENABLED (EnvMap=0, SkipShadow=1)" : "RESTORED", applied);
  }
  g_render_scenarios_bypassed = want_bypass;
#endif
}

void ObserveVdSwap(uint64_t source_frame_seq) {
#if defined(CRIMSON_SHIFT_HAS_FORZATECH_RENDER) && CRIMSON_SHIFT_HAS_FORZATECH_RENDER
  g_vdswap_seq.store(source_frame_seq, std::memory_order_release);
  crimson::guest_native::ui4_passive::FlushUi4FrameForVdSwap(source_frame_seq);
  ApplyFm4BypassRenderSettings();
  g_bridge.PublishCurrentSceneSnapshot(source_frame_seq);
#else
  OnVdSwapParity(source_frame_seq, false, false);
#endif
}

void ObserveSimStepComplete(uint32_t pose_ring_addr, const uint8_t* base) {
  (void)pose_ring_addr;
  (void)base;
}

void ObserveCameraHandoff(uint32_t director_addr, const uint8_t* base) {
  (void)director_addr;
  (void)base;
}

void ObserveTrackLoad(std::string_view track_name, std::string_view ribbon_name) {
#if defined(CRIMSON_SHIFT_HAS_FORZATECH_RENDER) && CRIMSON_SHIFT_HAS_FORZATECH_RENDER
  std::lock_guard lock(g_obs_mutex);
  if (!track_name.empty()) g_observed_track.assign(track_name);
  if (!ribbon_name.empty()) g_observed_ribbon.assign(ribbon_name);
  ++g_observed_track_gen;
  g_auth_lighting_store.ResetForTrackChange(g_observed_track_gen);
  g_world_oids_store.ResetForTrackChange(g_observed_track_gen, g_observed_ribbon);
#else
  (void)track_name;
  (void)ribbon_name;
#endif
}

void ObserveCarDraw(uint32_t car_obj_addr, const uint8_t* base) {
  (void)car_obj_addr;
  (void)base;
}

void ObserveRaceSession(uint32_t session_addr) {
#if defined(CRIMSON_SHIFT_HAS_FORZATECH_RENDER) && CRIMSON_SHIFT_HAS_FORZATECH_RENDER
  g_race_session_addr.store(session_addr, std::memory_order_release);
#else
  (void)session_addr;
#endif
}

void ObserveGameMode(uint32_t game_mode) {
#if defined(CRIMSON_SHIFT_HAS_FORZATECH_RENDER) && CRIMSON_SHIFT_HAS_FORZATECH_RENDER
  g_bridge.game_mode_.store(game_mode, std::memory_order_relaxed);
#else
  (void)game_mode;
#endif
}

void RequestParityBundle(std::string_view name) {
  RequestNamedParityBundle(std::string(name));
}

bool ShouldBypassGuest3dDisplayLists() {
#if defined(CRIMSON_SHIFT_HAS_FORZATECH_RENDER) && CRIMSON_SHIFT_HAS_FORZATECH_RENDER
  if (g_bridge.IsStage5ZeroXenosActive()) return true;
  return fm4_promotion::ShouldFastSkipStage4Pm4Ib(
      g_bridge.IsNativeActive(), g_bridge.IsBypassActive(),
      REXCVAR_GET(crimson_native_renderer_bypass_stage), 2u,
      REXCVAR_GET(crimson_native_renderer_compare));
#else
  return false;
#endif
}
bool ShouldBypassGuestDirect3dDraws() {
#if defined(CRIMSON_SHIFT_HAS_FORZATECH_RENDER) && CRIMSON_SHIFT_HAS_FORZATECH_RENDER
  if (g_bridge.IsStage5ZeroXenosActive()) return true;
  return fm4_promotion::ShouldFastSkipStage4Pm4Ib(
      g_bridge.IsNativeActive(), g_bridge.IsBypassActive(),
      REXCVAR_GET(crimson_native_renderer_bypass_stage), 3u,
      REXCVAR_GET(crimson_native_renderer_compare));
#else
  return false;
#endif
}
bool ShouldSkipDirect3dDraw(uint32_t device, const uint8_t* base) {
#if defined(CRIMSON_SHIFT_HAS_FORZATECH_RENDER) && CRIMSON_SHIFT_HAS_FORZATECH_RENDER
  if (g_bridge.IsStage5ZeroXenosActive()) return true;
  if (!ShouldBypassGuestDirect3dDraws() || !device || !base) return false;
  // Verified FM4 TU4 D3DDevice offsets (recomp.1/10/11/12/28):
  // +11068 record_flags (bit 7 = recording parent cmdbuf, bit 0 = occlusion query)
  const uint8_t record_flags = base[device + 11068u];
  if ((record_flags & 0x81u) != 0u) return false;
  const bool full_bypass = g_bridge.IsFullBypassActive();
  const bool keep_readbacks = g_bridge.HasReadbackExemptions();
  if (full_bypass && !keep_readbacks) return true;
  auto load32 = [&](uint32_t off) -> uint32_t {
    uint32_t be = 0u;
    std::memcpy(&be, base + device + off, sizeof(be));
    return rex::byte_swap(be);
  };
  // +10580 RB_MODECONTROL, +10548 RB_DEPTHCONTROL, +10372 RB_COLOR_INFO[0], +10460 RB_COLOR_MASK
  const uint32_t edram_mode = load32(10580u) & 0x7u;
  const uint32_t depth_ctrl = load32(10548u);
  const bool stencil_enable = (depth_ctrl & 0x1u) != 0u;
  const bool allow_mode =
      (edram_mode == 4u) || (edram_mode == 5u && (stencil_enable || keep_readbacks));
  if (!allow_mode) return true;
  const uint32_t fmt = (load32(10372u) >> 16) & 0xFu;
  if (fmt == 10u) {
    return full_bypass;  // k_2_10_10_10_AS_10_10_10_10 HUD pass: keep in Stage 3, skip in Stage 4
  }
  if ((fmt == 0u || fmt == 1u) && keep_readbacks) {
    const uint32_t rt0_mask = load32(10460u) & 0xFu;
    const bool stencil_or_zwrite = (depth_ctrl & 0x5u) != 0u;
    if (rt0_mask != 0u || stencil_or_zwrite) return false;  // Keep UI4 / cockpit gauge RTTs
  }
  return true;
#else
  (void)device;
  (void)base;
  return false;
#endif
}

void SetViewportAspectScale(float scale) { (void)scale; }
void SetNarrowView(bool narrow) {
#if defined(CRIMSON_SHIFT_HAS_FORZATECH_RENDER) && CRIMSON_SHIFT_HAS_FORZATECH_RENDER
  g_bridge.narrow_view_.store(narrow, std::memory_order_relaxed);
#else
  (void)narrow;
#endif
}
void SetGameViewActive(bool active) {
#if defined(CRIMSON_SHIFT_HAS_FORZATECH_RENDER) && CRIMSON_SHIFT_HAS_FORZATECH_RENDER
  g_bridge.game_view_active_.store(active, std::memory_order_relaxed);
#else
  (void)active;
#endif
}
void SetMapViewActive(bool active) {
#if defined(CRIMSON_SHIFT_HAS_FORZATECH_RENDER) && CRIMSON_SHIFT_HAS_FORZATECH_RENDER
  g_bridge.map_view_active_.store(active, std::memory_order_relaxed);
#else
  (void)active;
#endif
}
void SetPauseMenuOpen(bool open) {
#if defined(CRIMSON_SHIFT_HAS_FORZATECH_RENDER) && CRIMSON_SHIFT_HAS_FORZATECH_RENDER
  g_bridge.pause_menu_open_.store(open, std::memory_order_relaxed);
#else
  (void)open;
#endif
}

void ObserveMovieOpened(std::string_view guest_path, bool skip_requested) {
#if defined(CRIMSON_SHIFT_HAS_FORZATECH_RENDER) && CRIMSON_SHIFT_HAS_FORZATECH_RENDER
  g_bridge.ObserveMovieOpened(guest_path, skip_requested);
#else
  (void)guest_path;
  (void)skip_requested;
#endif
}
bool IsNativeFmvActive() {
#if defined(CRIMSON_SHIFT_HAS_FORZATECH_RENDER) && CRIMSON_SHIFT_HAS_FORZATECH_RENDER
  return g_bridge.IsNativeFmvActive();
#else
  return false;
#endif
}
bool ConsumeNativeFmvFinished() {
#if defined(CRIMSON_SHIFT_HAS_FORZATECH_RENDER) && CRIMSON_SHIFT_HAS_FORZATECH_RENDER
  return g_bridge.ConsumeNativeFmvFinished();
#else
  return false;
#endif
}
void CloseNativeFmv() {
#if defined(CRIMSON_SHIFT_HAS_FORZATECH_RENDER) && CRIMSON_SHIFT_HAS_FORZATECH_RENDER
  g_bridge.CloseNativeFmv();
#endif
}
bool ReadNativeFmvAudioStereo(float* out_interleaved_stereo, uint32_t frame_count,
                              uint32_t sample_rate_hz) {
  (void)sample_rate_hz;
#if defined(CRIMSON_SHIFT_HAS_FORZATECH_RENDER) && CRIMSON_SHIFT_HAS_FORZATECH_RENDER
  return g_bridge.ReadNativeFmvAudioStereo(out_interleaved_stereo, frame_count);
#else
  (void)out_interleaved_stereo;
  (void)frame_count;
  return false;
#endif
}

void PublishUi4CommandStreamRaw(const void* stream_ptr) {
#if defined(CRIMSON_SHIFT_HAS_FORZATECH_RENDER) && CRIMSON_SHIFT_HAS_FORZATECH_RENDER
  if (stream_ptr) {
    g_bridge.PublishUi4Stream(*static_cast<const ShiftUi4FixedFuncCommandStream*>(stream_ptr));
  }
#else
  (void)stream_ptr;
#endif
}

bool RenderCarThumbnailRgba(int32_t car_id, const char* media_name, uint32_t track_id,
                            uint32_t width, uint32_t height, uint64_t stable_id,
                            std::vector<uint8_t>& out_rgba, std::string* err_out) {
#if defined(CRIMSON_SHIFT_HAS_FORZATECH_RENDER) && CRIMSON_SHIFT_HAS_FORZATECH_RENDER
  return g_bridge.RenderCarThumbnailRgba(car_id, media_name, track_id, width, height, stable_id,
                                         out_rgba, err_out);
#else
  (void)car_id;
  (void)media_name;
  (void)track_id;
  (void)width;
  (void)height;
  (void)stable_id;
  (void)out_rgba;
  (void)err_out;
  return false;
#endif
}

bool ComposeCarLiveryNative(uint64_t stable_id, uint32_t base_rgb, uint32_t width, uint32_t height,
                            const void* layers_ptr, uint32_t layer_count, std::string* err_out) {
#if defined(CRIMSON_SHIFT_HAS_FORZATECH_RENDER) && CRIMSON_SHIFT_HAS_FORZATECH_RENDER
  return g_bridge.ComposeCarLiveryNative(stable_id, base_rgb, width, height, layers_ptr,
                                         layer_count, err_out);
#else
  (void)stable_id;
  (void)base_rgb;
  (void)width;
  (void)height;
  (void)layers_ptr;
  (void)layer_count;
  (void)err_out;
  return false;
#endif
}

bool IsStage5ZeroXenosActive() {
#if defined(CRIMSON_SHIFT_HAS_FORZATECH_RENDER) && CRIMSON_SHIFT_HAS_FORZATECH_RENDER
  return g_bridge.IsStage5ZeroXenosActive();
#else
  return false;
#endif
}

bool IsDllLoaded() {
#if defined(CRIMSON_SHIFT_HAS_FORZATECH_RENDER) && CRIMSON_SHIFT_HAS_FORZATECH_RENDER
  return g_bridge.IsDllLoaded();
#else
  return false;
#endif
}

bool IsNativeActive() {
#if defined(CRIMSON_SHIFT_HAS_FORZATECH_RENDER) && CRIMSON_SHIFT_HAS_FORZATECH_RENDER
  return g_bridge.IsNativeActive();
#else
  return false;
#endif
}

bool IsNativeFullBypassActive() {
  return IsNativeActive() && REXCVAR_GET(crimson_native_renderer_bypass_stage) >= 4u;
}

void GetF3TelemetrySnapshot(NativeF3TelemetrySnapshot& out) {
#if defined(CRIMSON_SHIFT_HAS_FORZATECH_RENDER) && CRIMSON_SHIFT_HAS_FORZATECH_RENDER
  g_bridge.GetF3TelemetrySnapshot(out);
#else
  out = {};
#endif
}

void NotifySaveDecrypted() {}
void PrewarmPlayerCar(int32_t car_id, const char* media_name, uint64_t stable_id) {
  (void)car_id;
  (void)media_name;
  (void)stable_id;
}
bool ShouldHoldLoadingScreenForPriming() { return false; }
void RegisterLoadingScreenDeadline(uint32_t renderer_guest_addr) { (void)renderer_guest_addr; }
void TriggerCollisionVfx(const double pos[3], const float normal[3], const float vel[3],
                         float rel_speed_mps, bool should_spark, bool glass_shatter) {
#if defined(CRIMSON_SHIFT_HAS_FORZATECH_RENDER) && CRIMSON_SHIFT_HAS_FORZATECH_RENDER
  g_bridge.TriggerCollisionVfx(pos, normal, vel, rel_speed_mps, should_spark, glass_shatter);
#else
  (void)pos; (void)normal; (void)vel; (void)rel_speed_mps; (void)should_spark; (void)glass_shatter;
#endif
}
void TriggerCollisionVfxEx(const double pos[3], const float normal[3], const float vel[3],
                           float rel_speed_mps, int32_t surface_index, bool is_scrape,
                           bool glass_shatter) {
#if defined(CRIMSON_SHIFT_HAS_FORZATECH_RENDER) && CRIMSON_SHIFT_HAS_FORZATECH_RENDER
  g_bridge.TriggerCollisionVfxEx(pos, normal, vel, rel_speed_mps, surface_index, is_scrape,
                                 glass_shatter);
#else
  (void)pos; (void)normal; (void)vel; (void)rel_speed_mps; (void)surface_index; (void)is_scrape; (void)glass_shatter;
#endif
}
void TriggerWorldVfx(uint32_t kind, const double pos[3], const float dir[3], float intensity) {
#if defined(CRIMSON_SHIFT_HAS_FORZATECH_RENDER) && CRIMSON_SHIFT_HAS_FORZATECH_RENDER
  g_bridge.TriggerWorldVfx(kind, pos, dir, intensity);
#else
  (void)kind; (void)pos; (void)dir; (void)intensity;
#endif
}
void TrimRenderCaches() {
#if defined(CRIMSON_SHIFT_HAS_FORZATECH_RENDER) && CRIMSON_SHIFT_HAS_FORZATECH_RENDER
  g_bridge.TrimCaches();
#endif
}
bool SetCarLiveryBlocks(uint64_t stable_id, const uint8_t* data, size_t data_bytes, uint32_t width,
                        uint32_t height, uint32_t format) {
  (void)stable_id;
  (void)data;
  (void)data_bytes;
  (void)width;
  (void)height;
  (void)format;
  return false;
}
bool SetCarDigitalGaugeRgba(uint64_t stable_id, const uint8_t* rgba, uint32_t width,
                            uint32_t height) {
  (void)stable_id;
  (void)rgba;
  (void)width;
  (void)height;
  return false;
}
bool SetCarDigitalGaugeBlocks(uint64_t stable_id, const uint8_t* data, size_t data_bytes,
                              uint32_t width, uint32_t height, uint32_t format) {
  (void)stable_id;
  (void)data;
  (void)data_bytes;
  (void)width;
  (void)height;
  (void)format;
  return false;
}
void ClearCarDigitalGauge(uint64_t stable_id) { (void)stable_id; }
void SetCarDamageEx(uint64_t stable_id, float body_dirt, float tyre_dirt, float overall_damage,
                    uint32_t detached_mask, uint32_t glass_broken_mask,
                    const float glass_damage[5]) {
  (void)stable_id;
  (void)body_dirt;
  (void)tyre_dirt;
  (void)overall_damage;
  (void)detached_mask;
  (void)glass_broken_mask;
  (void)glass_damage;
}
void ResetAutoExposure() {
#if defined(CRIMSON_SHIFT_HAS_FORZATECH_RENDER) && CRIMSON_SHIFT_HAS_FORZATECH_RENDER
  g_bridge.ResetAutoExposure();
#endif
}
void PublishGuestRaceStats(const GuestRaceStatsSnapshot& stats) { (void)stats; }
void PublishGuestProfileSettings(const GuestProfileHudSettings& settings) { (void)settings; }

bool BeginDualCapture(std::string* reason_out) {
#if defined(CRIMSON_SHIFT_HAS_FORZATECH_RENDER) && CRIMSON_SHIFT_HAS_FORZATECH_RENDER
  return g_bridge.BeginDualCapture(reason_out);
#else
  if (reason_out) *reason_out = "ForzaTech render bridge disabled at build time";
  return false;
#endif
}

bool WaitForDualCaptureReady(DualCaptureMeta& out_meta, uint32_t timeout_ms) {
#if defined(CRIMSON_SHIFT_HAS_FORZATECH_RENDER) && CRIMSON_SHIFT_HAS_FORZATECH_RENDER
  return g_bridge.WaitForDualCaptureReady(out_meta, timeout_ms);
#else
  (void)out_meta;
  (void)timeout_ms;
  return false;
#endif
}

void EndDualCapture() {
#if defined(CRIMSON_SHIFT_HAS_FORZATECH_RENDER) && CRIMSON_SHIFT_HAS_FORZATECH_RENDER
  g_bridge.EndDualCapture();
#endif
}

bool IsDualCaptureActive() {
#if defined(CRIMSON_SHIFT_HAS_FORZATECH_RENDER) && CRIMSON_SHIFT_HAS_FORZATECH_RENDER
  return g_bridge.IsDualCaptureActive();
#else
  return false;
#endif
}

void GetNativeRenderUiSnapshot(NativeRenderUiSnapshot& out) {
#if defined(CRIMSON_SHIFT_HAS_FORZATECH_RENDER) && CRIMSON_SHIFT_HAS_FORZATECH_RENDER
  g_bridge.GetNativeRenderUiSnapshot(out);
#else
  out = {};
#endif
}

void NotifyDebugOverlayVisible(bool visible) {
#if defined(CRIMSON_SHIFT_HAS_FORZATECH_RENDER) && CRIMSON_SHIFT_HAS_FORZATECH_RENDER
  g_bridge.debug_overlay_visible_.store(visible, std::memory_order_relaxed);
#else
  (void)visible;
#endif
}

uint32_t GetRenderAbiVersion() {
#if defined(CRIMSON_SHIFT_HAS_FORZATECH_RENDER) && CRIMSON_SHIFT_HAS_FORZATECH_RENDER
  return SHIFT_FORZATECH_RENDER_ABI_VERSION;
#else
  return 0u;
#endif
}

void SetSessionRecordingEnabled(bool enabled) {
#if defined(CRIMSON_SHIFT_HAS_FORZATECH_RENDER) && CRIMSON_SHIFT_HAS_FORZATECH_RENDER
  g_bridge.SetSessionRecordingEnabled(enabled);
#else
  (void)enabled;
#endif
}

size_t DrainRenderMissingEvents(std::vector<crimson::diagnostics::SessionMissingEvent>& out,
                                uint32_t max_events) {
#if defined(CRIMSON_SHIFT_HAS_FORZATECH_RENDER) && CRIMSON_SHIFT_HAS_FORZATECH_RENDER
  return g_bridge.DrainRenderMissingEvents(out, max_events);
#else
  (void)out;
  (void)max_events;
  return 0u;
#endif
}

bool DumpNativeFrameManifest(const std::filesystem::path& target_dir, bool deep) {
#if defined(CRIMSON_SHIFT_HAS_FORZATECH_RENDER) && CRIMSON_SHIFT_HAS_FORZATECH_RENDER
  return g_bridge.DumpNativeFrameManifest(target_dir, deep);
#else
  (void)target_dir;
  (void)deep;
  return false;
#endif
}

}  // namespace crimson::native_renderer::forzatech_bridge

// ---------------------------------------------------------------------------
// Read-Only FM4 TU v4 Guest Observer Hooks (M2 Lighting + M3 PVS/Smashables)
// Every hook calls the original TU4 function unconditionally (ZERO elision).
// ---------------------------------------------------------------------------
#if defined(CRIMSON_SHIFT_HAS_FORZATECH_RENDER) && CRIMSON_SHIFT_HAS_FORZATECH_RENDER

extern "C" REX_FUNC(__imp__sub_8295E448);  // CTrackPresentation::Render (alt/vtable 0x822804C0)
extern "C" REX_FUNC(__imp__sub_8295F0A8);  // CTrackPresentation::Render (alt virtual wrapper -> 8295E448)
extern "C" REX_FUNC(__imp__sub_823147E8);  // CTrackPresentation::Render (primary main-view)
extern "C" REX_FUNC(__imp__sub_82340F78);  // CCarPresentation_Unified::Render (virtual -> 82334DB0 -> 828FF098 -> 828EED98)
extern "C" REX_FUNC(__imp__sub_828FF098);  // CCarPresentation 3D submit wrapper (-> 828EED98)
extern "C" REX_FUNC(__imp__sub_828EED98);  // Car 3D mesh/const submit (-> 828EE7F0)
extern "C" REX_FUNC(__imp__sub_828EE7F0);  // Car 3D submesh submit
extern "C" REX_FUNC(__imp__sub_828DE588);  // Mirror + Windshield pass dispatcher (-> 828DC0D0, 828DBFE8, 828D99F0, 828D9D10)
extern "C" REX_FUNC(__imp__sub_828DC0D0);  // Mirror/windshield RT slot reset
extern "C" REX_FUNC(__imp__sub_828DBFE8);  // Mirror/windshield COM ref release
extern "C" REX_FUNC(__imp__sub_828D99F0);  // Rearview mirror 384x128 pass (1,046 draws)
extern "C" REX_FUNC(__imp__sub_828D9D10);  // Windshield 640x360 reflection pass
extern "C" REX_FUNC(__imp__sub_8236A7B0);  // CParticlePresentation_Unified::Render (virtual, 4,136 lines)
extern "C" REX_FUNC(__imp__sub_822B71E0);  // CRaceLineRenderData::Render virtual wrapper (-> 822F19A0)
extern "C" REX_FUNC(__imp__sub_822F19A0);  // CRaceLineRenderData::Render ribbon submit (2,429 lines)
extern "C" REX_FUNC(__imp__sub_823339F0);  // lighting.main_const_uploader
extern "C" REX_FUNC(__imp__sub_82931408);  // CTrackPresentation::LoadTrack
extern "C" REX_FUNC(__imp__sub_826E0E78);  // CRaceSession::LoadCollObjs
extern "C" REX_FUNC(__imp__sub_826E0320);  // CRaceSession::Start/Reset (vtbl 0x82001F88 slot 5)
extern "C" REX_FUNC(__imp__sub_826E3E68);  // CRaceSession::~CRaceSession (vtbl 0x82001F88 slot 0)
extern "C" REX_FUNC(__imp__sub_82AA9C50);  // CXMemHeapCollection::SetPoolFallback (Step 0)
extern "C" REX_FUNC(__imp__sub_8238E900);  // CoherentPoseRing::CommitSimStep (360 Hz physics)
extern "C" REX_FUNC(__imp__sub_8268CF90);  // CCamCockpit/Bumper/Hood/Driver::Update (vtbl slot 3)
extern "C" REX_FUNC(__imp__sub_823650B8);  // CCamFollow/FollowLow/FollowHigh::Update (vtbl slot 3)
extern "C" REX_FUNC(__imp__sub_826924E0);  // CCamAnimPlayer::Update (vtbl slot 3)
extern "C" REX_FUNC(__imp__sub_8268D3C8);  // CCamSide::Update (vtbl slot 3)
extern "C" REX_FUNC(__imp__sub_8268D220);  // CCamWheel::Update (vtbl slot 3)
extern "C" REX_FUNC(__imp__sub_8268E280);  // CCamCockpit/Bumper/Hood::Activate (vtbl slot 1)
extern "C" REX_FUNC(__imp__sub_8268D4D8);  // CCamFollow*::Activate (vtbl slot 1)
extern "C" REX_FUNC(__imp__sub_82682278);  // ICamera::OnDeactivate (vtbl slot 2)
extern "C" REX_FUNC(__imp__sub_828463E0);  // CCarLivery::BlitSectionToLivery
extern "C" REX_FUNC(__imp__sub_82957C00);  // CCarPresentation_Unified::LoadModel (vtbl slot 5)
extern "C" REX_FUNC(__imp__sub_823779A8);  // CCarPresentation_Unified::SetWorldTransform (vtbl slot 8)
extern "C" REX_FUNC(__imp__sub_8294EA58);  // CCarPresentation_Unified::SetTransform (vtbl slot 17)
extern "C" REX_FUNC(__imp__sub_8294EE10);  // CCarPresentation_Unified::SetPartTransform (slot 10)
extern "C" REX_FUNC(__imp__sub_8295B460);  // CCarPresentation_Unified::~dtor (vtbl slot 0)
extern "C" REX_FUNC(__imp__sub_822A61F0);  // CParticlePresentation_Unified::Update (vtbl slot 6)
extern "C" REX_FUNC(__imp__sub_8295F508);  // CParticlePresentation_Unified::~dtor (vtbl slot 0)
extern "C" REX_FUNC(__imp__sub_8295F660);  // CParticlePresentation_Unified(Ref)::~dtor (slot 0)
extern "C" REX_FUNC(__imp__sub_8295C738);  // CCrowdPresentation_Unified::Load (vtbl slot 5)
extern "C" REX_FUNC(__imp__sub_8295AE78);  // CCrowdPresentation_Unified::Render (vtbl slot 8)
extern "C" REX_FUNC(__imp__sub_8295BBB8);  // CCrowdPresentation_Unified::~dtor (vtbl slot 0)
extern "C" REX_FUNC(__imp__sub_8295CBB8);  // CCrowdPresentation_Unified(Ref)::~dtor (slot 0)
extern "C" REX_FUNC(__imp__sub_82950918);  // CAnimatedModelPresentation_Unified::LoadModel (slot 6)
extern "C" REX_FUNC(__imp__sub_82951CA0);  // CAnimatedModelPresentation_Unified::Render (slot 13)
extern "C" REX_FUNC(__imp__sub_8294FC08);  // CAnimatedModelPresentation_Unified::~dtor (slot 0)
extern "C" REX_FUNC(__imp__sub_8295CA68);  // CAnimatedModelPresentation_Unified(Ref)::~dtor (slot 0)

namespace crimson::native_renderer::forzatech_bridge {
namespace {

void ObserveTrackRenderEntry(uint32_t track_addr, uint32_t view_addr, uint32_t render_flags,
                             bool check_fog_mask, bool& out_is_main_lighting,
                             uint32_t& out_tod_idx) {
  out_is_main_lighting = false;
  out_tod_idx = 0u;
  auto* ks = rex::system::kernel_state();
  auto* mem = ks ? ks->memory() : nullptr;
  if (!mem || !track_addr || !view_addr) return;

  uint32_t pass_type = 0u;
  if (!SafeReadGuestU32(mem, view_addr + Fm4LightingLayout::kViewPassTypeOfs, pass_type)) {
    return;
  }
  if (pass_type < Fm4LightingLayout::kViewPassMainCamera) {
    // Observe FM4 Rearview Mirror pass (CMirrorRenderer 0x828D9BA8: fovY=15 deg -> p5~7.596,
    // aspect=4.5 -> p0~1.688) when rendered on non-main pass.
    float mv[16]{}, mp[16]{};
    if (SafeReadGuestMat4(mem, view_addr + 80u, mv) &&
        SafeReadGuestMat4(mem, view_addr + 208u, mp) &&
        std::fabs(mp[5]) > 6.5f && std::fabs(mp[5]) < 8.5f &&
        std::fabs(mp[0]) > 1.2f && std::fabs(mp[0]) < 2.2f) {
      std::lock_guard clk(g_obs_cam.mtx);
      std::memcpy(g_obs_cam.mirror_view_mat, mv, sizeof(mv));
      std::memcpy(g_obs_cam.mirror_proj_mat, mp, sizeof(mp));
      g_obs_cam.mirror_stamp = g_vdswap_seq.load(std::memory_order_acquire);
      g_obs_cam.mirror_valid = true;
    }
    return;
  }
  g_active_track_addr.store(track_addr, std::memory_order_release);
  (void)SafeReadGuestU32(mem, track_addr + Fm4LightingLayout::kTrackTodIndexOfs, out_tod_idx);

  float v_mat[16]{}, p_mat[16]{};
  float ref_eye[3]{};
  bool have_ref_eye = false;
  if (SafeReadGuestMat4(mem, view_addr + 80u, v_mat) &&
      SafeReadGuestMat4(mem, view_addr + 208u, p_mat)) {
    // Atomically snapshot render-thread CCarPresentation_Unified::SetWorldTransform
    // (sub_823779A8) world matrices alongside v_mat/p_mat on the exact same render-thread
    // tick so cars never lead or drift relative to the driving camera!
    std::unordered_map<uint32_t, std::array<float, 16>> latched_mats;
    {
      std::lock_guard rlk(g_rt_car_mats_mtx);
      latched_mats = g_rt_car_world_mats;
    }
    static std::atomic<uint32_t> s_latch_diag_count{0u};
    if (!latched_mats.empty() && s_latch_diag_count.fetch_add(1u, std::memory_order_relaxed) < 2u) {
      const auto& first = *latched_mats.begin();
      double ppos[3]{};
      float prx[3]{}, pry[3]{}, prz[3]{};
      const bool dec_ok = fm4_cars::DecodeCarPresWorldMat(first.second.data(), ppos, prx, pry, prz);
      REXLOG_INFO(
          "FM4 atomic camera-car latch (sub_823779A8): cars={} first_pres=0x{:08X} dec_ok={} "
          "r0=[{:.3f},{:.3f},{:.3f}] t=[{:.3f},{:.3f},{:.3f}]",
          latched_mats.size(), first.first, dec_ok ? 1 : 0, first.second[0], first.second[1],
          first.second[2], first.second[12], first.second[13], first.second[14]);
    }
    const uint64_t stamp = g_vdswap_seq.load(std::memory_order_acquire);
    {
      std::lock_guard clk(g_obs_cam.mtx);
      std::memcpy(g_obs_cam.view_mat, v_mat, sizeof(v_mat));
      std::memcpy(g_obs_cam.proj_mat, p_mat, sizeof(p_mat));
      g_obs_cam.frame_stamp = stamp;
      g_obs_cam.latched_car_pres_mats = std::move(latched_mats);
      g_obs_cam.latched_car_stamp = stamp;
      g_obs_cam.latched_cockpit_active =
          g_guest_cockpit_cam_active.load(std::memory_order_acquire);
      g_obs_cam.latched_cam_vtbl = g_guest_active_cam_vtbl.load(std::memory_order_relaxed);
      g_obs_cam.latched_cam_deactivate_seq =
          g_guest_cam_deactivate_seq.load(std::memory_order_acquire);
      const bool first_cam = !g_obs_cam.valid;
      g_obs_cam.valid = true;
      if (first_cam) {
        REXLOG_INFO(
            "FM4 main camera observed (pass={}, flags=0x{:X}, v_row0=[{:.3f},{:.3f},{:.3f}], "
            "p0={:.3f}, p5={:.3f}, p10={:.4f}, p14={:.4f})",
            pass_type, render_flags, v_mat[0], v_mat[4], v_mat[8], p_mat[0], p_mat[5], p_mat[10],
            p_mat[14]);
      }
    }
    double vp_tmp[16]{}, eye_tmp[3]{};
    float fov_tmp = 0.0f, zn_tmp = 0.0f, zf_tmp = 0.0f, p0_tmp = 0.0f, p5_tmp = 0.0f;
    if (BuildVulkanVpFromGuestView(v_mat, p_mat, REXCVAR_GET(crimson_native_negate_world_z),
                                   vp_tmp, eye_tmp, fov_tmp, zn_tmp, zf_tmp, p0_tmp, p5_tmp)) {
      ref_eye[0] = static_cast<float>(eye_tmp[0]);
      ref_eye[1] = static_cast<float>(eye_tmp[1]);
      ref_eye[2] = static_cast<float>(eye_tmp[2]);
      have_ref_eye = true;
    }
  }
  PollM3WorldOidsFromGuest(mem, track_addr, g_vdswap_seq.load(std::memory_order_acquire),
                           have_ref_eye ? ref_eye : nullptr);
  out_is_main_lighting = !check_fog_mask || ((render_flags & 0x33u) != 0u);
}

void CaptureM2AuthLightingAfterRender(uint32_t track_addr, uint32_t render_ctx_ofs,
                                      uint32_t tod_idx) {
  auto* ks = rex::system::kernel_state();
  auto* mem = ks ? ks->memory() : nullptr;
  if (!mem || !track_addr) return;

  const uint32_t render_ctx_addr = track_addr + render_ctx_ofs;
  if (!GuestRangeReadable(mem, render_ctx_addr, Fm4LightingLayout::kCtxMinSize)) return;
  const auto* ctx_bytes = mem->TranslateVirtual<const uint8_t*>(render_ctx_addr);

  // Read live c240 (shad_color) from D3DDevice VS constants (+5760) uploaded by sub_823339F0.
  const uint8_t* c240_bytes = nullptr;
  uint32_t d3d_dev = 0u;
  if (SafeReadGuestU32(mem, render_ctx_addr + Fm4LightingLayout::kCtxD3DDevicePtrOfs, d3d_dev) &&
      d3d_dev != 0u &&
      GuestRangeReadable(mem, d3d_dev + Fm4LightingLayout::kD3DDeviceVsC240Ofs, 16u)) {
    c240_bytes =
        mem->TranslateVirtual<const uint8_t*>(d3d_dev + Fm4LightingLayout::kD3DDeviceVsC240Ofs);
  }

  uint64_t tgen = 0u;
  {
    std::lock_guard olk(g_obs_mutex);
    tgen = g_observed_track_gen;
  }

  Fm4ObservedAuthLighting obs{};
  if (ExtractFm4AuthLightingFromRenderCtx(ctx_bytes, Fm4LightingLayout::kCtxMinSize, c240_bytes,
                                          c240_bytes ? 16u : 0u, tod_idx, false, obs)) {
    obs.track_addr = track_addr;
    obs.ctx_addr = render_ctx_addr;
    auto rd_u32 = [mem](uint32_t a, uint32_t& v) { return SafeReadGuestU32(mem, a, v); };
    auto rd_f32 = [mem](uint32_t a, float& v) { return SafeReadGuestF32(mem, a, v); };
    if (ExtractFm4TrackShL1(track_addr, rd_u32, rd_f32, obs.state.sh_l1_r, obs.state.sh_l1_g,
                            obs.state.sh_l1_b)) {
      obs.state.has_sh_l1 = 1u;
      obs.has_sh_l1 = true;
    }
    if (g_auth_lighting_store.Publish(obs, tgen, g_vdswap_seq.load(std::memory_order_acquire))) {
      static std::atomic<uint64_t> last_logged_gen{0u};
      if (last_logged_gen.exchange(tgen, std::memory_order_relaxed) != tgen) {
        REXLOG_INFO(
            "FM4 M2 AuthLighting published (gen={}, tod={}, has_sh_l1={}, "
            "sun_dir=[{:.3f},{:.3f},{:.3f}], sun_col=[{:.3f},{:.3f},{:.3f}], "
            "amb=[{:.3f},{:.3f},{:.3f}], fog=[near={:.1f}, dens={:.5f}], "
            "c247=[{:.3f},{:.3f},{:.3f}])",
            tgen, obs.tod_index, obs.has_sh_l1 ? 1 : 0, obs.state.sun_dir[0], obs.state.sun_dir[1],
            obs.state.sun_dir[2], obs.state.sun_color[0], obs.state.sun_color[1],
            obs.state.sun_color[2], obs.state.amb_color[0], obs.state.amb_color[1],
            obs.state.amb_color[2], obs.state.fog_consts[0], obs.state.fog_consts[3],
            obs.state.v2_lightmap_col1[0], obs.state.v2_lightmap_col1[1],
            obs.state.v2_lightmap_col1[2]);
      }
    }
  } else {
    static std::atomic<uint64_t> last_rej_gen{0u};
    if (last_rej_gen.exchange(tgen, std::memory_order_relaxed) != tgen) {
      float sd[4]{}, sc[4]{}, fc[4]{}, c247[4]{};
      detail::ReadBeF32x4(ctx_bytes, Fm4LightingLayout::kCtxSunDirC250, sd);
      detail::ReadBeF32x4(ctx_bytes, Fm4LightingLayout::kCtxSunColorC251, sc);
      detail::ReadBeF32x4(ctx_bytes, Fm4LightingLayout::kCtxFogConstsC241, fc);
      detail::ReadBeF32x4(ctx_bytes, Fm4LightingLayout::kCtxV2LightmapCol1C247, c247);
      REXLOG_WARN(
          "FM4 M2 AuthLighting rejected (gen={}, ctx=0x{:08X}, sun_dir=[{:.3f},{:.3f},{:.3f}], "
          "sun_col=[{:.3f},{:.3f},{:.3f}], fog=[{:.3f},{:.5f}], c247=[{:.3f},{:.3f},{:.3f}])",
          tgen, render_ctx_addr, sd[0], sd[1], sd[2], sc[0], sc[1], sc[2], fc[0], fc[3], c247[0],
          c247[1], c247[2]);
    }
  }
}

bool ShouldElideStage5SceneCullNow() {
  return ShouldElideStage5SceneCull(g_bridge.IsStage5ZeroXenosActive(), g_bridge.IsRendererReady(),
                                    crimson::guest_native::IsSceneCullEnabled(),
                                    REXCVAR_GET(crimson_native_renderer_compare),
                                    g_bridge.IsDualCaptureActive());
}

}  // namespace
}  // namespace crimson::native_renderer::forzatech_bridge

extern "C" REX_FUNC(sub_8295E448) {
  using namespace crimson::native_renderer::forzatech_bridge;
  const uint32_t track_addr = ctx.r3.u32;
  bool is_main_lighting = false;
  uint32_t tod_idx = 0u;
  ObserveTrackRenderEntry(track_addr, ctx.r8.u32, 0x33u, false, is_main_lighting, tod_idx);

  if (ShouldElideStage5SceneCullNow()) {
    uint64_t tgen = 0u;
    {
      std::lock_guard olk(g_obs_mutex);
      tgen = g_observed_track_gen;
    }
    const uint64_t seq = g_vdswap_seq.load(std::memory_order_acquire);
    if (g_auth_lighting_store.RefreshIfSameGenAndTod(tgen, tod_idx, seq)) {
      return;
    }
  }

  const uint32_t prev_track = g_tl_main_track_addr;
  const uint32_t prev_tod = g_tl_main_tod_index;
  const bool prev_main = g_tl_main_camera_pass;
  if (is_main_lighting) {
    g_tl_main_track_addr = track_addr;
    g_tl_main_tod_index = tod_idx;
    g_tl_main_camera_pass = true;
  }
  __imp__sub_8295E448(ctx, base);
  if (is_main_lighting) {
    CaptureM2AuthLightingAfterRender(track_addr, Fm4LightingLayout::kTrackAltRenderCtxOfs,
                                     tod_idx);
  }
  g_tl_main_track_addr = prev_track;
  g_tl_main_tod_index = prev_tod;
  g_tl_main_camera_pass = prev_main;
}

extern "C" REX_FUNC(sub_8295F0A8) {
  using namespace crimson::native_renderer::forzatech_bridge;
  const uint32_t track_addr = ctx.r3.u32;
  bool is_main_lighting = false;
  uint32_t tod_idx = 0u;
  ObserveTrackRenderEntry(track_addr, ctx.r9.u32, 0x33u, false, is_main_lighting, tod_idx);

  if (ShouldElideStage5SceneCullNow()) {
    uint64_t tgen = 0u;
    {
      std::lock_guard olk(g_obs_mutex);
      tgen = g_observed_track_gen;
    }
    const uint64_t seq = g_vdswap_seq.load(std::memory_order_acquire);
    if (g_auth_lighting_store.RefreshIfSameGenAndTod(tgen, tod_idx, seq)) {
      return;
    }
  }

  const uint32_t prev_track = g_tl_main_track_addr;
  const uint32_t prev_tod = g_tl_main_tod_index;
  const bool prev_main = g_tl_main_camera_pass;
  if (is_main_lighting) {
    g_tl_main_track_addr = track_addr;
    g_tl_main_tod_index = tod_idx;
    g_tl_main_camera_pass = true;
  }
  __imp__sub_8295F0A8(ctx, base);
  if (is_main_lighting) {
    CaptureM2AuthLightingAfterRender(track_addr, Fm4LightingLayout::kTrackAltRenderCtxOfs,
                                     tod_idx);
  }
  g_tl_main_track_addr = prev_track;
  g_tl_main_tod_index = prev_tod;
  g_tl_main_camera_pass = prev_main;
}

extern "C" REX_FUNC(sub_823147E8) {
  using namespace crimson::native_renderer::forzatech_bridge;
  const uint32_t track_addr = ctx.r3.u32;
  bool is_main_lighting = false;
  uint32_t tod_idx = 0u;
  ObserveTrackRenderEntry(track_addr, ctx.r9.u32, ctx.r7.u32, true, is_main_lighting, tod_idx);

  if (ShouldElideStage5SceneCullNow()) {
    uint64_t tgen = 0u;
    {
      std::lock_guard olk(g_obs_mutex);
      tgen = g_observed_track_gen;
    }
    const uint64_t seq = g_vdswap_seq.load(std::memory_order_acquire);
    if (g_auth_lighting_store.RefreshIfSameGenAndTod(tgen, tod_idx, seq)) {
      return;
    }
  }

  const uint32_t prev_track = g_tl_main_track_addr;
  const uint32_t prev_tod = g_tl_main_tod_index;
  const bool prev_main = g_tl_main_camera_pass;
  if (is_main_lighting) {
    g_tl_main_track_addr = track_addr;
    g_tl_main_tod_index = tod_idx;
    g_tl_main_camera_pass = true;
  }
  __imp__sub_823147E8(ctx, base);
  if (is_main_lighting) {
    CaptureM2AuthLightingAfterRender(track_addr, Fm4LightingLayout::kTrackPrimaryRenderCtxOfs,
                                     tod_idx);
  }
  g_tl_main_track_addr = prev_track;
  g_tl_main_tod_index = prev_tod;
  g_tl_main_camera_pass = prev_main;
}

// Stage 5 scene_cull: Car 3D mesh/const submit elision (leaves sub_823779A8 pose,
// sub_8294EE10 wheel/part bones, sub_828463E0 vinyl liveries, and CDigitalGauge intact).
extern "C" REX_FUNC(sub_82340F78) {
  if (crimson::native_renderer::forzatech_bridge::ShouldElideStage5SceneCullNow()) {
    ctx.r3.u64 = 0u;
    return;
  }
  __imp__sub_82340F78(ctx, base);
}

extern "C" REX_FUNC(sub_828FF098) {
  if (crimson::native_renderer::forzatech_bridge::ShouldElideStage5SceneCullNow()) return;
  __imp__sub_828FF098(ctx, base);
}

extern "C" REX_FUNC(sub_828EED98) {
  if (crimson::native_renderer::forzatech_bridge::ShouldElideStage5SceneCullNow()) return;
  __imp__sub_828EED98(ctx, base);
}

extern "C" REX_FUNC(sub_828EE7F0) {
  if (crimson::native_renderer::forzatech_bridge::ShouldElideStage5SceneCullNow()) return;
  __imp__sub_828EE7F0(ctx, base);
}

// Stage 5 scene_cull: Rearview mirror (384x128, 1,046 draws) + Windshield (640x360)
// elision while preserving *(self+7656)=r4, RT reset (sub_828DC0D0), and COM release (sub_828DBFE8).
extern "C" REX_FUNC(sub_828DE588) {
  if (crimson::native_renderer::forzatech_bridge::ShouldElideStage5SceneCullNow()) {
    const uint32_t self = ctx.r3.u32;
    if (self && base) {
      base[self + 7656u] = ctx.r4.u8;
      ctx.r3.u64 = self;
      __imp__sub_828DC0D0(ctx, base);
      ctx.r3.u64 = self;
      __imp__sub_828DBFE8(ctx, base);
    }
    return;
  }
  __imp__sub_828DE588(ctx, base);
}

extern "C" REX_FUNC(sub_828D99F0) {
  if (crimson::native_renderer::forzatech_bridge::ShouldElideStage5SceneCullNow()) return;
  __imp__sub_828D99F0(ctx, base);
}

extern "C" REX_FUNC(sub_828D9D10) {
  if (crimson::native_renderer::forzatech_bridge::ShouldElideStage5SceneCullNow()) return;
  __imp__sub_828D9D10(ctx, base);
}

// Stage 5 scene_cull: Particle 3D render submit (4,136 lines, 100% virtual).
extern "C" REX_FUNC(sub_8236A7B0) {
  using namespace crimson::native_renderer::forzatech_bridge;
  if (ShouldElideStage5SceneCullNow()) {
    const uint32_t pres_addr = ctx.r3.u32;
    if (pres_addr) {
      uint64_t tgen = 0u;
      {
        std::lock_guard olk(g_obs_mutex);
        tgen = g_observed_track_gen;
      }
      g_vfx_registry.OnParticlePresActive(pres_addr, tgen,
                                          g_vdswap_seq.load(std::memory_order_acquire));
    }
    return;
  }
  __imp__sub_8236A7B0(ctx, base);
}

// Stage 5 scene_cull: Driving line / ribbon 3D render submit (2,429 lines).
extern "C" REX_FUNC(sub_822B71E0) {
  if (crimson::native_renderer::forzatech_bridge::ShouldElideStage5SceneCullNow()) return;
  __imp__sub_822B71E0(ctx, base);
}

extern "C" REX_FUNC(sub_822F19A0) {
  if (crimson::native_renderer::forzatech_bridge::ShouldElideStage5SceneCullNow()) return;
  __imp__sub_822F19A0(ctx, base);
}

extern "C" REX_FUNC(sub_823339F0) {
  using namespace crimson::native_renderer::forzatech_bridge;
  if (g_tl_main_camera_pass) {
    const uint32_t render_ctx_addr = ctx.r3.u32;
    const uint32_t blk_addr = ctx.r4.u32;
    auto* ks = rex::system::kernel_state();
    auto* mem = ks ? ks->memory() : nullptr;
    if (mem && render_ctx_addr &&
        GuestRangeReadable(mem, render_ctx_addr, Fm4LightingLayout::kCtxMinSize)) {
      const auto* ctx_bytes = mem->TranslateVirtual<const uint8_t*>(render_ctx_addr);
      const uint8_t* blk_bytes =
          (blk_addr && GuestRangeReadable(mem, blk_addr, Fm4LightingLayout::kBlkMinSize))
              ? mem->TranslateVirtual<const uint8_t*>(blk_addr)
              : nullptr;

      Fm4ObservedAuthLighting obs{};
      if (ExtractFm4AuthLightingFromRenderCtx(
              ctx_bytes, Fm4LightingLayout::kCtxMinSize, blk_bytes,
              blk_bytes ? Fm4LightingLayout::kBlkMinSize : 0u, g_tl_main_tod_index, false, obs)) {
        obs.track_addr = g_tl_main_track_addr;
        obs.ctx_addr = render_ctx_addr;
        // Attach per-ribbon L1 .sh probe grid coefficients if present.
        if (g_tl_main_track_addr) {
          auto rd_u32 = [mem](uint32_t a, uint32_t& v) { return SafeReadGuestU32(mem, a, v); };
          auto rd_f32 = [mem](uint32_t a, float& v) { return SafeReadGuestF32(mem, a, v); };
          if (ExtractFm4TrackShL1(g_tl_main_track_addr, rd_u32, rd_f32, obs.state.sh_l1_r,
                                  obs.state.sh_l1_g, obs.state.sh_l1_b)) {
            obs.state.has_sh_l1 = 1u;
            obs.has_sh_l1 = true;
          }
        }
        uint64_t tgen = 0u;
        {
          std::lock_guard olk(g_obs_mutex);
          tgen = g_observed_track_gen;
        }
        if (g_auth_lighting_store.Publish(obs, tgen, g_vdswap_seq.load(std::memory_order_acquire))) {
          static std::atomic<uint64_t> last_logged_gen{0u};
          if (last_logged_gen.exchange(tgen, std::memory_order_relaxed) != tgen) {
            REXLOG_INFO(
                "FM4 M2 AuthLighting published (gen={}, tod={}, has_sh_l1={}, sun_dir=[{:.2f},{:.2f},{:.2f}], "
                "fog=[near={:.1f}, dens={:.5f}], c247=[{:.2f},{:.2f},{:.2f}])",
                tgen, obs.tod_index, obs.has_sh_l1 ? 1 : 0, obs.state.sun_dir[0],
                obs.state.sun_dir[1], obs.state.sun_dir[2], obs.state.fog_consts[0],
                obs.state.fog_consts[3], obs.state.v2_lightmap_col1[0],
                obs.state.v2_lightmap_col1[1], obs.state.v2_lightmap_col1[2]);
          }
        }
      } else {
        uint64_t tgen = 0u;
        {
          std::lock_guard olk(g_obs_mutex);
          tgen = g_observed_track_gen;
        }
        static std::atomic<uint64_t> last_rej_gen{0u};
        if (last_rej_gen.exchange(tgen, std::memory_order_relaxed) != tgen) {
          float sd[4]{}, sc[4]{}, fc[4]{}, c247[4]{}, c240[4]{};
          detail::ReadBeF32x4(ctx_bytes, Fm4LightingLayout::kCtxSunDirC250, sd);
          detail::ReadBeF32x4(ctx_bytes, Fm4LightingLayout::kCtxSunColorC251, sc);
          detail::ReadBeF32x4(ctx_bytes, Fm4LightingLayout::kCtxFogConstsC241, fc);
          detail::ReadBeF32x4(ctx_bytes, Fm4LightingLayout::kCtxV2LightmapCol1C247, c247);
          if (blk_bytes) detail::ReadBeF32x4(blk_bytes, Fm4LightingLayout::kBlkShadColorC240, c240);
          REXLOG_WARN(
              "FM4 M2 AuthLighting rejected (gen={}, ctx=0x{:08X}, blk=0x{:08X}, "
              "sun_dir=[{:.3f},{:.3f},{:.3f}], sun_col=[{:.3f},{:.3f},{:.3f}], "
              "fog=[{:.3f},{:.3f},{:.3f},{:.5f}], c247=[{:.3f},{:.3f},{:.3f}], "
              "c240=[{:.3f},{:.3f},{:.3f}])",
              tgen, render_ctx_addr, blk_addr, sd[0], sd[1], sd[2], sc[0], sc[1], sc[2], fc[0],
              fc[1], fc[2], fc[3], c247[0], c247[1], c247[2], c240[0], c240[1], c240[2]);
        }
      }
    }
  }
  __imp__sub_823339F0(ctx, base);
}

extern "C" REX_FUNC(sub_82931408) {
  using namespace crimson::native_renderer::forzatech_bridge;
  const uint32_t track_addr = ctx.r3.u32;
  __imp__sub_82931408(ctx, base);

  auto* ks = rex::system::kernel_state();
  auto* mem = ks ? ks->memory() : nullptr;
  if (mem && track_addr) {
    auto rd_u32 = [mem](uint32_t a, uint32_t& v) { return SafeReadGuestU32(mem, a, v); };
    auto rd_u8 = [mem](uint32_t a, uint8_t& v) { return SafeReadGuestU8(mem, a, v); };
    std::string track_name;
    (void)fm4_world_oids::ReadGuestStdString(track_addr + fm4_world_oids::kTrackNameStringOfs,
                                             rd_u32, rd_u8, track_name);
    uint32_t ribbon_idx = 0u, tod_idx = 0u;
    (void)SafeReadGuestU32(mem, track_addr + fm4_world_oids::kTrackRibbonIndexOfs, ribbon_idx);
    (void)SafeReadGuestU32(mem, track_addr + fm4_world_oids::kTrackTodIndexOfs, tod_idx);

    if (!track_name.empty()) {
      std::string new_spec;
      uint32_t new_tod = 0u;
      {
        std::lock_guard olk(g_obs_mutex);
        g_observed_track = track_name;
        g_observed_ribbon = FormatRibbonName(ribbon_idx < 64u ? ribbon_idx : 0u);
        g_observed_tod_index = (tod_idx < 32u) ? tod_idx : 0u;
        ++g_observed_track_gen;
        g_auth_lighting_store.ResetForTrackChange(g_observed_track_gen);
        g_world_oids_store.ResetForTrackChange(g_observed_track_gen, g_observed_ribbon);
        g_vfx_registry.ResetForTrackChange(g_observed_track_gen);
        g_pose_ring.Reset();
        new_spec = g_observed_track + "/" + g_observed_ribbon;
        new_tod = g_observed_tod_index;
        REXLOG_INFO("FM4 CTrackPresentation::LoadTrack observed: track={} ribbon={} tod={} gen={}",
                    g_observed_track, g_observed_ribbon, g_observed_tod_index, g_observed_track_gen);
      }
      g_bridge.RequestAsyncWorldSwitch(new_spec, 0.0, 0.0, new_tod);
    }
  }
}

extern "C" REX_FUNC(sub_826E0E78) {
  using namespace crimson::native_renderer::forzatech_bridge;
  const uint32_t session_addr = ctx.r3.u32;
  __imp__sub_826E0E78(ctx, base);
  if (session_addr) {
    g_race_session_addr.store(session_addr, std::memory_order_release);
  }
}

extern "C" REX_FUNC(sub_826E0320) {
  using namespace crimson::native_renderer::forzatech_bridge;
  const uint32_t session_addr = ctx.r3.u32;
  __imp__sub_826E0320(ctx, base);
  if (session_addr) {
    g_race_session_addr.store(session_addr, std::memory_order_release);
  }
}

extern "C" REX_FUNC(sub_826E3E68) {
  using namespace crimson::native_renderer::forzatech_bridge;
  const uint32_t session_addr = ctx.r3.u32;
  uint32_t expected = session_addr;
  g_race_session_addr.compare_exchange_strong(expected, 0u, std::memory_order_acq_rel);
  g_pose_ring.Reset();
  g_guest_cockpit_cam_active.store(false, std::memory_order_release);
  g_guest_active_cam_vtbl.store(0u, std::memory_order_release);
  {
    std::lock_guard rlk(g_rt_car_mats_mtx);
    g_rt_car_world_mats.clear();
  }
  {
    std::lock_guard olk(g_obs_mutex);
    g_vfx_registry.ResetForTrackChange(g_observed_track_gen);
  }
  __imp__sub_826E3E68(ctx, base);
}

// Step 0 Prerequisite Fix (verified .local/re/suite01_bernese_root_cause.md):
// Keep CXMemHeapCollection pool 32 (streamingGPU) falling back to pool 34 (fixedGPU, ~33 MB free)
// in 1P instead of 6 (NONE), preventing Xenos streamingGPU OOM on Alps / Camino road decks!
extern "C" REX_FUNC(sub_82AA9C50) {
  using namespace crimson::native_renderer::forzatech_bridge;
  if (ctx.r4.u32 == fm4_cars::kPoolStreamingGpu && ctx.r5.u32 == fm4_cars::kPoolFallbackNone) {
    ctx.r5.u64 = fm4_cars::kPoolFallbackFixedGpu;
    static std::atomic<bool> logged_once{false};
    if (!logged_once.exchange(true, std::memory_order_relaxed)) {
      REXLOG_INFO(
          "FM4 Step 0: retained pool 32 (streamingGPU) -> pool 34 (fixedGPU) fallback in 1P");
    }
  }
  __imp__sub_82AA9C50(ctx, base);
}

// Guest-authoritative active driving camera observer via virtual vtable slots
// (vt[1] Activate, vt[2] OnDeactivate, vt[3] Update — all dispatched via bctrl).
// Replaces the distance-threshold cockpit heuristic completely.
namespace crimson::native_renderer::forzatech_bridge {
namespace {
void ObserveActiveCameraObject(uint32_t cam_va) {
  if (auto* ks = rex::system::kernel_state(); ks && ks->memory() && cam_va >= 0x10000u) {
    uint32_t vtbl = 0u;
    if (SafeReadGuestU32(ks->memory(), cam_va, vtbl) && vtbl >= 0x82000000u &&
        vtbl < 0x84000000u) {
      const bool is_cockpit = fm4_cars::IsFm4CockpitCameraVtable(vtbl);
      g_guest_cockpit_cam_active.store(is_cockpit, std::memory_order_release);
      g_guest_cam_update_seq.store(g_vdswap_seq.load(std::memory_order_acquire),
                                   std::memory_order_release);
      if (g_guest_active_cam_vtbl.exchange(vtbl, std::memory_order_relaxed) != vtbl) {
        REXLOG_INFO("FM4 driving camera vtable -> 0x{:08X} (cockpit={})", vtbl,
                    is_cockpit ? 1 : 0);
      }
    }
  }
}
}  // namespace
}  // namespace crimson::native_renderer::forzatech_bridge

extern "C" REX_FUNC(sub_8268CF90) {  // CCamCockpit/Bumper/Hood/Driver::Update (vt[3])
  crimson::native_renderer::forzatech_bridge::ObserveActiveCameraObject(ctx.r3.u32);
  __imp__sub_8268CF90(ctx, base);
}

extern "C" REX_FUNC(sub_823650B8) {  // CCamFollow/FollowLow/FollowHigh::Update (vt[3])
  crimson::native_renderer::forzatech_bridge::ObserveActiveCameraObject(ctx.r3.u32);
  __imp__sub_823650B8(ctx, base);
}

extern "C" REX_FUNC(sub_826924E0) {  // CCamAnimPlayer::Update (vt[3])
  crimson::native_renderer::forzatech_bridge::ObserveActiveCameraObject(ctx.r3.u32);
  __imp__sub_826924E0(ctx, base);
}

extern "C" REX_FUNC(sub_8268D3C8) {  // CCamSide::Update (vt[3])
  crimson::native_renderer::forzatech_bridge::ObserveActiveCameraObject(ctx.r3.u32);
  __imp__sub_8268D3C8(ctx, base);
}

extern "C" REX_FUNC(sub_8268D220) {  // CCamWheel::Update (vt[3])
  crimson::native_renderer::forzatech_bridge::ObserveActiveCameraObject(ctx.r3.u32);
  __imp__sub_8268D220(ctx, base);
}

extern "C" REX_FUNC(sub_8268E280) {  // CCamCockpit/Bumper/Hood::Activate (vt[1])
  crimson::native_renderer::forzatech_bridge::ObserveActiveCameraObject(ctx.r3.u32);
  __imp__sub_8268E280(ctx, base);
}

extern "C" REX_FUNC(sub_8268D4D8) {  // CCamFollow*::Activate (vt[1])
  crimson::native_renderer::forzatech_bridge::ObserveActiveCameraObject(ctx.r3.u32);
  __imp__sub_8268D4D8(ctx, base);
}

extern "C" REX_FUNC(sub_82682278) {
  using namespace crimson::native_renderer::forzatech_bridge;
  const uint32_t cam_va = ctx.r3.u32;
  if (auto* ks = rex::system::kernel_state(); ks && ks->memory() && cam_va >= 0x10000u) {
    uint32_t vtbl = 0u;
    if (SafeReadGuestU32(ks->memory(), cam_va, vtbl) && vtbl >= 0x82000000u &&
        vtbl < 0x84000000u) {
      g_guest_cam_deactivate_seq.fetch_add(1u, std::memory_order_acq_rel);
      if (fm4_cars::IsFm4CockpitCameraVtable(vtbl)) {
        g_guest_cockpit_cam_active.store(false, std::memory_order_release);
      }
    }
  }
  __imp__sub_82682278(ctx, base);
}

// M4: 360 Hz physics step counter (sub_8238E900).
// Note: PublishCurrentSceneSnapshot reads guest-authoritative car transforms directly from
// sub_823779A8 (latched_car_mats) + CCarPresentation; avoid redundant 360 Hz 8-car extraction
// on the physics thread.
extern "C" REX_FUNC(sub_8238E900) {
  using namespace crimson::native_renderer::forzatech_bridge;
  __imp__sub_8238E900(ctx, base);
  (void)g_sim_step_seq.fetch_add(1u, std::memory_order_relaxed);
}

// M4: Vinyl livery bake observer (CCarLivery::BlitSectionToLivery, sub_828463E0).
extern "C" REX_FUNC(sub_828463E0) {
  using namespace crimson::native_renderer::forzatech_bridge;
  __imp__sub_828463E0(ctx, base);
  g_livery_bake_gen.fetch_add(1u, std::memory_order_release);
}

// M4: CCarPresentation_Unified::LoadModel (vtbl 0x821578BC slot 5).
extern "C" REX_FUNC(sub_82957C00) {
  using namespace crimson::native_renderer::forzatech_bridge;
  const uint32_t pres_addr = ctx.r3.u32;
  __imp__sub_82957C00(ctx, base);
  auto* ks = rex::system::kernel_state();
  auto* mem = ks ? ks->memory() : nullptr;
  if (mem && pres_addr) {
    auto rd_u32 = [mem](uint32_t a, uint32_t& v) { return SafeReadGuestU32(mem, a, v); };
    auto rd_u8 = [mem](uint32_t a, uint8_t& v) { return SafeReadGuestU8(mem, a, v); };
    std::string raw_path;
    (void)fm4_world_oids::ReadGuestStdString(pres_addr + fm4_cars::kCarPresCarbinPathStrOfs,
                                             rd_u32, rd_u8, raw_path, 128u);
    uint8_t is_slod = 0u;
    (void)SafeReadGuestU8(mem, pres_addr + fm4_cars::kCarPresIsSlodU8Ofs, is_slod);
    const bool slod_flag = (is_slod != 0u) || fm4_cars::PathContainsSlod(raw_path);
    const std::string stem = fm4_cars::ExtractCarMediaStem(raw_path);
    g_pres_car_registry.OnLoadOrTouch(pres_addr, stem, slod_flag,
                                      g_vdswap_seq.load(std::memory_order_acquire));
    REXLOG_INFO("FM4 CCarPresentation::LoadModel observed: pres=0x{:08X} raw='{}' stem='{}' slod={}",
                pres_addr, raw_path, stem, slod_flag ? 1 : 0);
  }
}

// M4: CCarPresentation_Unified::SetWorldTransform (vtbl 0x821578BC slot 8, 100% virtual).
// Verified TU4 ABI (sub_828D5918 -> sub_823779A8):
//   r3 = CCarPresentation_Unified*, r4..r10 = m[0..13] (hi32=even, lo32=odd),
//   caller stack r1+88..95 = m[14..15].
extern "C" REX_FUNC(sub_823779A8) {
  using namespace crimson::native_renderer::forzatech_bridge;
  const uint32_t pres_addr = ctx.r3.u32;
  const uint32_t caller_sp = ctx.r1.u32;
  const uint64_t gprs[7] = {ctx.r4.u64, ctx.r5.u64, ctx.r6.u64, ctx.r7.u64,
                            ctx.r8.u64, ctx.r9.u64, ctx.r10.u64};
  auto* ks = rex::system::kernel_state();
  auto* mem = ks ? ks->memory() : nullptr;
  if (mem && pres_addr >= 0x10000u) {
    std::array<float, 16> m{};
    for (int i = 0; i < 7; ++i) {
      const uint32_t hi = uint32_t(gprs[i] >> 32u);
      const uint32_t lo = uint32_t(gprs[i] & 0xFFFFFFFFu);
      std::memcpy(&m[size_t(i) * 2u + 0u], &hi, sizeof(float));
      std::memcpy(&m[size_t(i) * 2u + 1u], &lo, sizeof(float));
    }
    if (SafeReadGuestF32(mem, caller_sp + 88u, m[14]) &&
        SafeReadGuestF32(mem, caller_sp + 92u, m[15])) {
      std::lock_guard rlk(g_rt_car_mats_mtx);
      g_rt_car_world_mats[pres_addr] = m;
    }
  }
  __imp__sub_823779A8(ctx, base);
}

// M4: CCarPresentation_Unified::SetTransform (vtbl 0x821578BC slot 17).
extern "C" REX_FUNC(sub_8294EA58) {
  using namespace crimson::native_renderer::forzatech_bridge;
  const uint32_t pres_addr = ctx.r3.u32;
  __imp__sub_8294EA58(ctx, base);
  if (pres_addr) {
    g_pres_car_registry.OnLoadOrTouch(pres_addr, std::string{}, false,
                                      g_vdswap_seq.load(std::memory_order_acquire));
  }
}

// M4: CCarPresentation_Unified::SetPartTransform (vtbl 0x821578BC slot 10, Autovista *_SLOD).
// Verified ABI from sub_8294EE10: r3=pres, r4=part_idx, 64 B row-major 4x4 in r5..r10
// (hi32=even float, lo32=odd float) + caller stack r1+80..95 (row 3 translation).
extern "C" REX_FUNC(sub_8294EE10) {
  using namespace crimson::native_renderer::forzatech_bridge;
  const uint32_t pres_addr = ctx.r3.u32;
  const uint32_t part_idx = ctx.r4.u32;
  const uint32_t caller_sp = ctx.r1.u32;
  const uint64_t gprs[6] = {ctx.r5.u64, ctx.r6.u64, ctx.r7.u64,
                            ctx.r8.u64, ctx.r9.u64, ctx.r10.u64};
  auto* ks = rex::system::kernel_state();
  auto* mem = ks ? ks->memory() : nullptr;
  if (mem && pres_addr && part_idx < fm4_cars::Fm4PresentationCarRegistry::kMaxBonesPerCar) {
    float m[16]{};
    for (int i = 0; i < 6; ++i) {
      const uint32_t hi = uint32_t(gprs[i] >> 32u);
      const uint32_t lo = uint32_t(gprs[i] & 0xFFFFFFFFu);
      std::memcpy(&m[i * 2 + 0], &hi, sizeof(float));
      std::memcpy(&m[i * 2 + 1], &lo, sizeof(float));
    }
    bool stack_ok = true;
    for (int k = 0; k < 4; ++k) {
      if (!SafeReadGuestF32(mem, caller_sp + 80u + uint32_t(k) * 4u, m[12 + k])) {
        stack_ok = false;
        break;
      }
    }
    if (stack_ok) {
      g_pres_car_registry.OnSetPartTransform(pres_addr, part_idx, m,
                                             g_vdswap_seq.load(std::memory_order_acquire));
    }
  }
  __imp__sub_8294EE10(ctx, base);
}

// M4: CCarPresentation_Unified::~CCarPresentation_Unified (vtbl 0x821578BC slot 0).
extern "C" REX_FUNC(sub_8295B460) {
  using namespace crimson::native_renderer::forzatech_bridge;
  const uint32_t pres_addr = ctx.r3.u32;
  if (pres_addr) {
    g_pres_car_registry.OnDestroy(pres_addr);
  }
  __imp__sub_8295B460(ctx, base);
}

// ---------------------------------------------------------------------------
// M5: Particles, Crowds, and Animated Model Presentation Virtual Hooks
// ---------------------------------------------------------------------------
extern "C" REX_FUNC(sub_822A61F0) {
  using namespace crimson::native_renderer::forzatech_bridge;
  const uint32_t pres_addr = ctx.r3.u32;
  __imp__sub_822A61F0(ctx, base);
  if (pres_addr) {
    uint64_t tgen = 0u;
    {
      std::lock_guard olk(g_obs_mutex);
      tgen = g_observed_track_gen;
    }
    g_vfx_registry.OnParticlePresActive(pres_addr, tgen,
                                        g_vdswap_seq.load(std::memory_order_acquire));
  }
}

extern "C" REX_FUNC(sub_8295F508) {
  using namespace crimson::native_renderer::forzatech_bridge;
  if (ctx.r3.u32) g_vfx_registry.OnParticlePresDestroy(ctx.r3.u32);
  __imp__sub_8295F508(ctx, base);
}

extern "C" REX_FUNC(sub_8295F660) {
  using namespace crimson::native_renderer::forzatech_bridge;
  if (ctx.r3.u32) g_vfx_registry.OnParticlePresDestroy(ctx.r3.u32);
  __imp__sub_8295F660(ctx, base);
}

extern "C" REX_FUNC(sub_8295C738) {
  using namespace crimson::native_renderer::forzatech_bridge;
  const uint32_t pres_addr = ctx.r3.u32;
  __imp__sub_8295C738(ctx, base);
  if (pres_addr) {
    uint64_t tgen = 0u;
    {
      std::lock_guard olk(g_obs_mutex);
      tgen = g_observed_track_gen;
    }
    g_vfx_registry.OnCrowdPresActive(pres_addr, tgen,
                                     g_vdswap_seq.load(std::memory_order_acquire));
  }
}

extern "C" REX_FUNC(sub_8295AE78) {
  using namespace crimson::native_renderer::forzatech_bridge;
  const uint32_t pres_addr = ctx.r3.u32;
  const bool stage4_skip = ShouldBypassGuest3dDisplayLists() && g_bridge.IsFullBypassActive();
  if (!stage4_skip) {
    __imp__sub_8295AE78(ctx, base);
  }
  auto* ks = rex::system::kernel_state();
  auto* mem = ks ? ks->memory() : nullptr;
  if (mem && pres_addr) {
    uint64_t tgen = 0u;
    {
      std::lock_guard olk(g_obs_mutex);
      tgen = g_observed_track_gen;
    }
    const uint64_t seq = g_vdswap_seq.load(std::memory_order_acquire);
    // Extract static track crowd clusters at most once per (pres_addr, track_gen) or every 60 frames.
    static std::atomic<uint64_t> last_crowd_key{0u};
    static std::atomic<uint64_t> last_crowd_seq{0u};
    const uint64_t key = (tgen << 32) | uint64_t(pres_addr);
    const uint64_t prev_seq = last_crowd_seq.load(std::memory_order_relaxed);
    if (last_crowd_key.load(std::memory_order_relaxed) != key || seq >= prev_seq + 60u) {
      auto rd_u32 = [mem](uint32_t a, uint32_t& v) { return SafeReadGuestU32(mem, a, v); };
      auto rd_u16 = [mem](uint32_t a, uint16_t& v) { return SafeReadGuestU16(mem, a, v); };
      auto rd_u8 = [mem](uint32_t a, uint8_t& v) { return SafeReadGuestU8(mem, a, v); };
      auto rd_f32 = [mem](uint32_t a, float& v) { return SafeReadGuestF32(mem, a, v); };
      std::vector<ShiftCrowdSpectatorState> specs;
      uint64_t chash = 0u;
      if (fm4_vfx::ExtractFm4Crowds(pres_addr, rd_u32, rd_u16, rd_u8, rd_f32,
                                    REXCVAR_GET(crimson_native_negate_world_z), specs, chash)) {
        g_vfx_registry.PublishCrowdSnapshot(pres_addr, tgen, seq, std::move(specs), chash);
        last_crowd_key.store(key, std::memory_order_relaxed);
        last_crowd_seq.store(seq, std::memory_order_relaxed);
      } else {
        g_vfx_registry.OnCrowdPresActive(pres_addr, tgen, seq);
      }
    } else {
      g_vfx_registry.OnCrowdPresActive(pres_addr, tgen, seq);
    }
  }
}

extern "C" REX_FUNC(sub_8295BBB8) {
  using namespace crimson::native_renderer::forzatech_bridge;
  if (ctx.r3.u32) g_vfx_registry.OnCrowdPresDestroy(ctx.r3.u32);
  __imp__sub_8295BBB8(ctx, base);
}

extern "C" REX_FUNC(sub_8295CBB8) {
  using namespace crimson::native_renderer::forzatech_bridge;
  if (ctx.r3.u32) g_vfx_registry.OnCrowdPresDestroy(ctx.r3.u32);
  __imp__sub_8295CBB8(ctx, base);
}

extern "C" REX_FUNC(sub_82950918) {
  using namespace crimson::native_renderer::forzatech_bridge;
  const uint32_t pres_addr = ctx.r3.u32;
  const uint32_t path_arg = ctx.r4.u32;
  std::string path_str;
  auto* ks = rex::system::kernel_state();
  auto* mem = ks ? ks->memory() : nullptr;
  if (mem && path_arg) {
    auto rd_u32 = [mem](uint32_t a, uint32_t& v) { return SafeReadGuestU32(mem, a, v); };
    auto rd_u8 = [mem](uint32_t a, uint8_t& v) { return SafeReadGuestU8(mem, a, v); };
    if (!fm4_world_oids::ReadGuestStdString(path_arg, rd_u32, rd_u8, path_str, 160u) ||
        path_str.empty()) {
      for (uint32_t i = 0u; i < 160u; ++i) {
        uint8_t ch = 0u;
        if (!SafeReadGuestU8(mem, path_arg + i, ch) || ch == 0u) break;
        if (ch < 0x20u || ch >= 0x7Fu) {
          path_str.clear();
          break;
        }
        path_str.push_back(char(ch));
      }
    }
  }
  __imp__sub_82950918(ctx, base);
  if (pres_addr) {
    uint64_t tgen = 0u;
    {
      std::lock_guard olk(g_obs_mutex);
      tgen = g_observed_track_gen;
    }
    g_vfx_registry.OnAnimPresLoadOrTouch(pres_addr, path_str, tgen,
                                         g_vdswap_seq.load(std::memory_order_acquire));
  }
}

extern "C" REX_FUNC(sub_82951CA0) {
  using namespace crimson::native_renderer::forzatech_bridge;
  const uint32_t pres_addr = ctx.r3.u32;
  const bool stage4_skip = ShouldBypassGuest3dDisplayLists() && g_bridge.IsFullBypassActive();
  if (!stage4_skip) {
    __imp__sub_82951CA0(ctx, base);
  }
  if (pres_addr) {
    uint64_t tgen = 0u;
    {
      std::lock_guard olk(g_obs_mutex);
      tgen = g_observed_track_gen;
    }
    g_vfx_registry.OnAnimPresLoadOrTouch(pres_addr, std::string{}, tgen,
                                         g_vdswap_seq.load(std::memory_order_acquire));
  }
}

extern "C" REX_FUNC(sub_8294FC08) {
  using namespace crimson::native_renderer::forzatech_bridge;
  if (ctx.r3.u32) g_vfx_registry.OnAnimPresDestroy(ctx.r3.u32);
  __imp__sub_8294FC08(ctx, base);
}

extern "C" REX_FUNC(sub_8295CA68) {
  using namespace crimson::native_renderer::forzatech_bridge;
  if (ctx.r3.u32) g_vfx_registry.OnAnimPresDestroy(ctx.r3.u32);
  __imp__sub_8295CA68(ctx, base);
}

// Verified FM4 TU4 void-return D3DDevice direct-draw emitters (0 caller r3 reads) +
// DynamicRenderSettings scenario constructor (0x828F18F0).
extern "C" REX_FUNC(__imp__sub_823102C8);
extern "C" REX_FUNC(__imp__sub_82310B30);
extern "C" REX_FUNC(__imp__sub_8233A718);
extern "C" REX_FUNC(__imp__sub_82370E10);
extern "C" REX_FUNC(__imp__sub_826E90F0);
extern "C" REX_FUNC(__imp__sub_828F18F0);

extern "C" REX_FUNC(sub_823102C8) {
  if (crimson::native_renderer::forzatech_bridge::ShouldSkipDirect3dDraw(ctx.r3.u32, base)) return;
  __imp__sub_823102C8(ctx, base);
}

extern "C" REX_FUNC(sub_82310B30) {
  if (crimson::native_renderer::forzatech_bridge::ShouldSkipDirect3dDraw(ctx.r3.u32, base)) return;
  __imp__sub_82310B30(ctx, base);
}

extern "C" REX_FUNC(sub_8233A718) {
  if (crimson::native_renderer::forzatech_bridge::ShouldSkipDirect3dDraw(ctx.r3.u32, base)) return;
  __imp__sub_8233A718(ctx, base);
}

extern "C" REX_FUNC(sub_82370E10) {
  if (crimson::native_renderer::forzatech_bridge::ShouldSkipDirect3dDraw(ctx.r3.u32, base)) return;
  __imp__sub_82370E10(ctx, base);
}

extern "C" REX_FUNC(sub_826E90F0) {
  if (crimson::native_renderer::forzatech_bridge::ShouldSkipDirect3dDraw(ctx.r3.u32, base)) return;
  __imp__sub_826E90F0(ctx, base);
}

extern "C" REX_FUNC(sub_828F18F0) {
  __imp__sub_828F18F0(ctx, base);
  if (ctx.r3.u32) {
    crimson::native_renderer::forzatech_bridge::RegisterFm4RenderScenario(ctx.r3.u32);
  }
}

#endif  // CRIMSON_SHIFT_HAS_FORZATECH_RENDER
