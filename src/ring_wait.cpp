// Crimson Shift - FM4 TU4 D3D ring-space wait without busy spinning.
//
// FM4's D3D ring-space wait poll at 0x826EDE50 (verified in default_tu4.bin /
// fm4.gpr: cctpl + 32x db16cyc + cctpm polling *(D3DDevice + 11024)) returns 1
// to keep waiting and 0 when space is free. Running the original poll first
// preserves all bookkeeping and hang checks, then blocking on GpuWriteSequence
// avoids pinning a host CPU core while the CP drains the ring.

#include <chrono>
#include <cstdint>

#include <rex/cvar.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>
#include <rex/system/gpu_write_signal.h>

REXCVAR_DEFINE_INT32(crimson_ring_wait_us, 1000, "Crimson",
                     "Longest sleep, in microseconds, after each poll of FM4's wait for "
                     "ring-buffer space that answers keep waiting; 0 keeps the game's busy poll")
    .range(0, 100000)
    .lifecycle(rex::cvar::Lifecycle::kHotReload);

extern "C" REX_FUNC(__imp__sub_826EDE50);

extern "C" REX_FUNC(sub_826EDE50) {
  const int32_t wait_us = REXCVAR_GET(crimson_ring_wait_us);
  const uint32_t seen = wait_us > 0 ? rex::system::GpuWriteSequence() : 0;
  __imp__sub_826EDE50(ctx, base);
  if (wait_us > 0 && ctx.r3.u32 == 1) {
    rex::system::WaitForGpuWrite(seen, std::chrono::microseconds(wait_us));
  }
}
