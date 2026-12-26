// Crimson Shift - Active UI4 screen-name reader & transition logger (FM4 TU4)

#include "ui4_screen_logger.h"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#include <rex/logging.h>
#include <rex/system/xmemory.h>

#include "diagnostics.h"

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>
#endif

namespace crimson::ui4 {
namespace {

// Verified TU4 addresses & offsets (config/mod/fm4-symbols.toml & wave0_symbols_and_census.md):
constexpr uint32_t kUi4SingletonAddr = 0x82DC380Cu;
constexpr uint32_t kUi4LayerVecOffset = 0x38u;
constexpr uint32_t kLayerStride = 148u;
constexpr uint32_t kScreenSlotIdOffset = 0x0Cu;
constexpr uint32_t kScreenNameStrOffset = 0x10u;
constexpr uint32_t kScreenBgfStrOffset = 0x30u;
constexpr uint32_t kScreenChildOffset = 0xB8u;

std::atomic<const uint8_t*> g_mem_base{nullptr};
std::mutex g_mutex;
std::string g_last_summary;

bool IsGuestAddrValid(uint32_t addr, uint32_t size) {
  if (addr < 0x10000u) return false;
  if (uint64_t(addr) + size > 0x100000000ull) return false;
  return true;
}

bool SafeReadBytes(const uint8_t* base, uint32_t guest_addr, void* dst, uint32_t size) {
  if (!base || !IsGuestAddrValid(guest_addr, size)) return false;
  const uint8_t* src = base + guest_addr + rex::memory::detail::PhysicalHostOffset(guest_addr);
#if defined(_WIN32)
  MEMORY_BASIC_INFORMATION mbi{};
  if (VirtualQuery(src, &mbi, sizeof(mbi)) == 0) return false;
  if (mbi.State != MEM_COMMIT) return false;
  const DWORD prot = mbi.Protect & 0xFFu;
  if (prot == PAGE_NOACCESS || (mbi.Protect & PAGE_GUARD)) return false;
  const uintptr_t region_end = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
  if (reinterpret_cast<uintptr_t>(src) + size > region_end) return false;
#endif
  std::memcpy(dst, src, size);
  return true;
}

bool ReadBE32(const uint8_t* base, uint32_t addr, uint32_t& out) {
  uint8_t b[4]{};
  if (!SafeReadBytes(base, addr, b, 4)) return false;
  out = (uint32_t(b[0]) << 24) | (uint32_t(b[1]) << 16) | (uint32_t(b[2]) << 8) | uint32_t(b[3]);
  return true;
}

bool ReadBE16(const uint8_t* base, uint32_t addr, uint16_t& out) {
  uint8_t b[2]{};
  if (!SafeReadBytes(base, addr, b, 2)) return false;
  out = uint16_t((uint16_t(b[0]) << 8) | uint16_t(b[1]));
  return true;
}

// Xbox 360 Release Dinkumware std::string layout (verified in sub_82334380):
//   +0x00: union { char buf[16]; uint32_t ptr; }
//   +0x10: uint32_t size
//   +0x14: uint32_t capacity (SSO when < 16)
std::string ReadMsvcString(const uint8_t* base, uint32_t str_addr) {
  uint32_t len = 0, cap = 0;
  if (!ReadBE32(base, str_addr + 0x10u, len) || !ReadBE32(base, str_addr + 0x14u, cap)) {
    return {};
  }
  if (len == 0 || len > 128 || cap < len || cap > 4096) return {};
  uint32_t data_addr = str_addr;
  if (cap >= 16u) {
    if (!ReadBE32(base, str_addr + 0x00u, data_addr)) return {};
  }
  std::string out(len, '\0');
  if (!SafeReadBytes(base, data_addr, out.data(), len)) return {};
  for (char c : out) {
    if (static_cast<unsigned char>(c) < 0x20 || static_cast<unsigned char>(c) > 0x7E) {
      return {};
    }
  }
  return out;
}

}  // namespace

void SetGuestMemoryBase(const uint8_t* base) {
  g_mem_base.store(base, std::memory_order_release);
}

std::string PollAndLog(uint64_t frame) {
  const uint8_t* base = g_mem_base.load(std::memory_order_acquire);
  if (!base) return {};

  uint32_t ui4 = 0;
  if (!ReadBE32(base, kUi4SingletonAddr, ui4) || ui4 == 0) return {};

  uint32_t vec_ptr = 0;
  if (!ReadBE32(base, ui4 + kUi4LayerVecOffset, vec_ptr) || vec_ptr == 0) return {};

  uint32_t begin = 0, end = 0;
  if (!ReadBE32(base, vec_ptr + 0u, begin) || !ReadBE32(base, vec_ptr + 4u, end)) return {};
  if (begin == 0 || end <= begin || (end - begin) > kLayerStride * 32u) return {};

  const uint32_t layer_count = (end - begin) / kLayerStride;
  std::string summary;
  std::string top_name;
  std::string top_bgf;
  uint16_t top_slot = 0;

  for (uint32_t i = 0; i < layer_count; ++i) {
    const uint32_t layer = begin + i * kLayerStride;
    uint32_t count = 0, sentinel = 0;
    if (!ReadBE32(base, layer + 4u, count) || count == 0 || count > 64u) continue;
    if (!ReadBE32(base, layer + 0u, sentinel) || sentinel == 0) continue;
    uint32_t top_node = 0, screen = 0;
    if (!ReadBE32(base, sentinel + 4u, top_node) || top_node == 0) continue;
    if (!ReadBE32(base, top_node + 12u, screen) || screen == 0) continue;

    // Follow child chain (up to 8 hops) to capture leaf sub-screen too.
    for (int hop = 0; hop < 8; ++hop) {
      uint32_t child = 0;
      if (!ReadBE32(base, screen + kScreenChildOffset, child) || child == 0) break;
      screen = child;
    }

    uint16_t slot = 0;
    ReadBE16(base, screen + kScreenSlotIdOffset, slot);
    std::string name = ReadMsvcString(base, screen + kScreenNameStrOffset);
    std::string bgf = ReadMsvcString(base, screen + kScreenBgfStrOffset);
    if (name.empty()) continue;

    if (!summary.empty()) summary += ",";
    summary += "L" + std::to_string(i) + ":" + name;
    top_name = name;
    top_bgf = bgf;
    top_slot = slot;
  }

  if (summary.empty()) {
    static std::atomic<bool> logged_diag{false};
    if (!logged_diag.exchange(true)) {
      REXLOG_INFO("UI4 diag [frame={}]: ui4=0x{:08X} vec=0x{:08X} begin=0x{:08X} end=0x{:08X} layers={}",
                  frame, ui4, vec_ptr, begin, end, layer_count);
    }
    return {};
  }

  bool changed = false;
  {
    std::lock_guard lock(g_mutex);
    if (summary != g_last_summary) {
      g_last_summary = summary;
      changed = true;
    }
  }
  if (changed) {
    REXLOG_INFO("UI4 screen [frame={}]: top={} (slot={}) stack=[{}] bgf={}", frame, top_name,
                top_slot, summary, top_bgf);
    diagnostics::RecordEvent("ui4.screen_changed", {{"frame", std::to_string(frame)},
                                                    {"top", top_name},
                                                    {"slot", std::to_string(top_slot)},
                                                    {"stack", summary},
                                                    {"bgf", top_bgf}});
  }
  return summary;
}

std::string CurrentSummary() {
  std::lock_guard lock(g_mutex);
  return g_last_summary;
}

}  // namespace crimson::ui4
