// Guards x86-64-v3 / FMA3 builds on CPUs lacking required ISA extensions.
#if (defined(CRIMSON_SHIFT_CPU_BASELINE_FMA) || defined(__AVX2__)) && \
    (defined(__x86_64__) || defined(_M_X64))

#include <cstdint>
#include <cstdio>

#include "platform/host_platform.h"

#include <cpuid.h>

namespace {

bool CpuRunsFma() {
  unsigned int eax = 0, ebx = 0, ecx = 0, edx = 0;
  if (!__get_cpuid(1, &eax, &ebx, &ecx, &edx)) return false;
  constexpr unsigned int kFma = 1u << 12, kOsXsave = 1u << 27, kAvx = 1u << 28;
  if ((ecx & (kFma | kOsXsave | kAvx)) != (kFma | kOsXsave | kAvx)) return false;
  uint32_t low = 0, high = 0;
  __asm__ volatile("xgetbv" : "=a"(low), "=d"(high) : "c"(0));
  return (low & 0x6u) == 0x6u;
}

bool CpuRunsV3() {
  unsigned int eax = 0, ebx = 0, ecx = 0, edx = 0;
  if (!__get_cpuid(1, &eax, &ebx, &ecx, &edx)) return false;
  constexpr unsigned int kMovbe = 1u << 22, kF16c = 1u << 29;
  if ((ecx & (kMovbe | kF16c)) != (kMovbe | kF16c)) return false;
  if (!__get_cpuid_count(7, 0, &eax, &ebx, &ecx, &edx)) return false;
  constexpr unsigned int kBmi1 = 1u << 3, kAvx2 = 1u << 5, kBmi2 = 1u << 8;
  if ((ebx & (kBmi1 | kAvx2 | kBmi2)) != (kBmi1 | kAvx2 | kBmi2)) return false;
  if (!__get_cpuid(0x80000001u, &eax, &ebx, &ecx, &edx)) return false;
  constexpr unsigned int kLzcnt = 1u << 5;
  return (ecx & kLzcnt) != 0;
}

const bool g_cpu_checked = [] {
  const char* missing = nullptr;
  if (!CpuRunsFma()) {
    missing = "FMA3";
  }
#if defined(__AVX2__)
  else if (!CpuRunsV3()) {
    missing = "x86-64-v3 (AVX2, BMI2, MOVBE)";
  }
#endif
  if (missing) {
    char message[256];
    std::snprintf(message, sizeof(message),
                  "This build of Crimson Shift requires %s instructions, which this CPU does not "
                  "support.",
                  missing);
    crimson::platform::ShowFatalError("Unsupported CPU", message);
    crimson::platform::ExitImmediately(50);
  }
  return true;
}();

}  // namespace

#endif
