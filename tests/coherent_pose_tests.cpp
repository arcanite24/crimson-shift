#include "native_renderer/forzatech_bridge/coherent_pose_snapshot.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>

using namespace crimson::native_renderer::forzatech_bridge;

namespace {

void Check(bool cond, const char* msg) {
  if (!cond) {
    std::fprintf(stderr, "FAIL: %s\n", msg);
    std::exit(1);
  }
}

}  // namespace

int main() {
  CoherentPoseRing<> ring;
  CoherentSimPoseSnapshot out{};
  Check(!ring.ReadLatest(0x40000000u, 100u, 1000u, 100000000u, out),
        "empty ring must fail ReadLatest");

  CoherentSimPoseSnapshot s0{};
  s0.sim_step_seq = 1u;
  s0.steady_ns = 10'000'000u;
  s0.world_addr = 0x41230000u;
  s0.track_id = 190u;
  s0.car_count = 2u;
  s0.valid = 1u;
  s0.camera_valid = 1u;
  s0.cars[0].stable_id = 0x101u;
  s0.cars[0].race_slot = 0u;
  s0.cars[0].position[0] = 10.0;
  s0.cars[1].stable_id = 0x202u;
  s0.cars[1].race_slot = 1u;
  s0.cars[1].position[0] = -4.0;

  Check(ring.Publish(s0), "Publish s0 must succeed");
  Check(ring.publish_count() == 1u, "publish_count == 1");

  CoherentSimPoseSnapshot s1 = s0;
  s1.sim_step_seq = 2u;
  s1.steady_ns = 20'000'000u;
  s1.cars[0].position[0] = 20.0;
  s1.cars[1].position[0] = 4.0;
  Check(ring.Publish(s1), "Publish s1 must succeed");

  // Midpoint interpolation between 10 ms and 20 ms -> 15 ms must yield x=15.0 and x=0.0.
  Check(ring.ReadInterpolated(0x41230000u, 190u, 15'000'000u, 50'000'000u, out),
        "ReadInterpolated midpoint must succeed");
  const auto* c0 = FindCoherentCarPose(out, 0x101u);
  const auto* c1 = FindCoherentCarPoseBySlot(out, 1u);
  Check(c0 != nullptr && std::fabs(c0->position[0] - 15.0) < 1e-5,
        "Interpolated car 0 position must be 15.0");
  Check(c1 != nullptr && std::fabs(c1->position[0] - 0.0) < 1e-5,
        "Interpolated car 1 (by slot) position must be 0.0");

  // Wraparound (>4 publishes) + negative controls.
  for (uint32_t i = 3u; i <= 8u; ++i) {
    s1.sim_step_seq = i;
    s1.steady_ns = static_cast<uint64_t>(i) * 10'000'000u;
    Check(ring.Publish(s1), "Wraparound publish must succeed");
  }
  Check(ring.publish_count() == 8u, "publish_count == 8 after wraparound");
  Check(!ring.ReadLatest(0x49990000u, 190u, 81'000'000u, 50'000'000u, out),
        "mismatched world_addr must fail");
  Check(!ring.ReadLatest(0x41230000u, 330u, 81'000'000u, 50'000'000u, out),
        "mismatched track_id must fail");
  Check(!ring.ReadLatest(0x41230000u, 190u, 200'000'000u, 50'000'000u, out),
        "stale snapshot must fail");

  std::printf("PASS: coherent_pose_tests\n");
  return 0;
}
