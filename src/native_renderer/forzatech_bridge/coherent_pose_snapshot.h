#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace crimson::native_renderer::forzatech_bridge {

// Wait-free snapshot of FM4 sim-step camera + vehicle poses captured at the
// sim-step completion boundary so CaptureGuestScene reads a coherent simulation
// tick and supports smooth interpolation between fixed 360 Hz physics ticks and
// unlocked 60/120/144/240 Hz display refresh rates.
struct CoherentWheelPose {
  float omega_rad_s = 0.0f;
  float spin_rad = 0.0f;
  float steer_rad = 0.0f;
  float radius = 0.33f;
  float local_centre[3]{};
  float contact_pos[3]{};
  uint8_t contact = 0u;
  uint8_t has_contact_pos = 0u;
  uint8_t valid_vis_hub = 0u;
  uint8_t pad = 0u;
};

struct CoherentCarPose {
  uint32_t stable_id = 0u;
  uint32_t race_slot = 0u;
  uint8_t exact_chassis_transform = 0u;
  uint8_t valid_vis_hubs = 0u;
  uint8_t has_front_steer = 0u;
  uint8_t pad = 0u;
  double position[3]{};
  float rx[3]{1.0f, 0.0f, 0.0f};
  float ry[3]{0.0f, 1.0f, 0.0f};
  float rz[3]{0.0f, 0.0f, 1.0f};
  float velocity[3]{};
  float front_steer_rad = 0.0f;
  CoherentWheelPose wheels[4]{};
};

struct CoherentSimPoseSnapshot {
  static constexpr uint32_t kMaxCars = 16u;
  uint64_t sim_step_seq = 0u;
  uint64_t steady_ns = 0u;
  uint32_t world_addr = 0u;
  uint32_t track_id = 0u;
  uint32_t game_mode = 0u;
  uint32_t camera_mode = 0u;
  uint32_t player_stable_id = 0u;
  uint32_t car_count = 0u;
  float fov_rad = 1.0472f;
  float aspect = 16.0f / 9.0f;
  float near_plane = 0.25f;
  float far_plane = 20000.0f;
  uint8_t camera_valid = 0u;
  uint8_t valid = 0u;
  uint8_t pad[2]{};
  float v_guest[16]{};
  CoherentCarPose cars[kMaxCars]{};
};

inline const CoherentCarPose* FindCoherentCarPose(const CoherentSimPoseSnapshot& snap,
                                                  uint32_t stable_id) {
  const uint32_t n = (snap.car_count <= CoherentSimPoseSnapshot::kMaxCars)
                         ? snap.car_count
                         : CoherentSimPoseSnapshot::kMaxCars;
  for (uint32_t i = 0u; i < n; ++i) {
    if (snap.cars[i].stable_id == stable_id) return &snap.cars[i];
  }
  return nullptr;
}

inline const CoherentCarPose* FindCoherentCarPoseBySlot(const CoherentSimPoseSnapshot& snap,
                                                        uint32_t race_slot) {
  const uint32_t n = (snap.car_count <= CoherentSimPoseSnapshot::kMaxCars)
                         ? snap.car_count
                         : CoherentSimPoseSnapshot::kMaxCars;
  for (uint32_t i = 0u; i < n; ++i) {
    if (snap.cars[i].race_slot == race_slot) return &snap.cars[i];
  }
  return nullptr;
}

inline void OrthonormalizeBasis(float rx[3], float ry[3], float rz[3]) {
  auto norm = [](float v[3]) {
    const float len = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (len > 1e-6f) {
      v[0] /= len;
      v[1] /= len;
      v[2] /= len;
    }
  };
  norm(rz);
  // rx = normalize(cross(ry, rz))
  float nx[3] = {
      ry[1] * rz[2] - ry[2] * rz[1],
      ry[2] * rz[0] - ry[0] * rz[2],
      ry[0] * rz[1] - ry[1] * rz[0],
  };
  norm(nx);
  rx[0] = nx[0];
  rx[1] = nx[1];
  rx[2] = nx[2];
  // ry = cross(rz, rx)
  ry[0] = rz[1] * rx[2] - rz[2] * rx[1];
  ry[1] = rz[2] * rx[0] - rz[0] * rx[2];
  ry[2] = rz[0] * rx[1] - rz[1] * rx[0];
  norm(ry);
}

inline CoherentSimPoseSnapshot InterpolateSnapshots(const CoherentSimPoseSnapshot& prev,
                                                    const CoherentSimPoseSnapshot& curr,
                                                    float alpha) {
  const float a = std::clamp(alpha, 0.0f, 1.0f);
  if (a >= 1.0f - 1e-5f) return curr;
  if (a <= 1e-5f) return prev;
  CoherentSimPoseSnapshot out = curr;
  const float inv = 1.0f - a;
  for (int i = 0; i < 16; ++i) {
    out.v_guest[i] = prev.v_guest[i] * inv + curr.v_guest[i] * a;
  }
  out.fov_rad = prev.fov_rad * inv + curr.fov_rad * a;
  const uint32_t n = std::min(curr.car_count, CoherentSimPoseSnapshot::kMaxCars);
  for (uint32_t i = 0u; i < n; ++i) {
    const CoherentCarPose* pcar = FindCoherentCarPose(prev, curr.cars[i].stable_id);
    if (!pcar) continue;
    auto& dst = out.cars[i];
    for (int k = 0; k < 3; ++k) {
      dst.position[k] = pcar->position[k] * static_cast<double>(inv) +
                        curr.cars[i].position[k] * static_cast<double>(a);
      dst.velocity[k] = pcar->velocity[k] * inv + curr.cars[i].velocity[k] * a;
      dst.rx[k] = pcar->rx[k] * inv + curr.cars[i].rx[k] * a;
      dst.ry[k] = pcar->ry[k] * inv + curr.cars[i].ry[k] * a;
      dst.rz[k] = pcar->rz[k] * inv + curr.cars[i].rz[k] * a;
    }
    OrthonormalizeBasis(dst.rx, dst.ry, dst.rz);
    dst.front_steer_rad = pcar->front_steer_rad * inv + curr.cars[i].front_steer_rad * a;
    for (int w = 0; w < 4; ++w) {
      dst.wheels[w].spin_rad = pcar->wheels[w].spin_rad * inv + curr.cars[i].wheels[w].spin_rad * a;
      dst.wheels[w].steer_rad = pcar->wheels[w].steer_rad * inv + curr.cars[i].wheels[w].steer_rad * a;
    }
  }
  return out;
}

template <typename SnapshotT = CoherentSimPoseSnapshot>
class CoherentPoseRing {
 public:
  static constexpr uint32_t kSlotCount = 4u;
  static constexpr uint32_t kSlotMask = kSlotCount - 1u;

  void Reset() {
    publish_count_.store(0u, std::memory_order_release);
    published_index_.store(0u, std::memory_order_release);
    for (auto& slot : slots_) {
      slot.seq.store(0u, std::memory_order_release);
      slot.data = {};
    }
    writer_busy_.store(false, std::memory_order_release);
  }

  bool Publish(const SnapshotT& src) {
    if (writer_busy_.exchange(true, std::memory_order_acquire)) {
      return false;
    }
    const uint32_t next_idx = (published_index_.load(std::memory_order_relaxed) + 1u) & kSlotMask;
    Slot& slot = slots_[next_idx];
    const uint64_t seq = slot.seq.load(std::memory_order_relaxed);
    slot.seq.store(seq + 1u, std::memory_order_release);
    std::atomic_thread_fence(std::memory_order_release);
    std::memcpy(&slot.data, &src, sizeof(SnapshotT));
    slot.seq.store(seq + 2u, std::memory_order_release);
    published_index_.store(next_idx, std::memory_order_release);
    publish_count_.fetch_add(1u, std::memory_order_release);
    writer_busy_.store(false, std::memory_order_release);
    return true;
  }

  bool ReadSlotSafe(uint32_t idx, SnapshotT& out) const {
    const Slot& slot = slots_[idx & kSlotMask];
    for (int attempt = 0; attempt < 4; ++attempt) {
      const uint64_t seq0 = slot.seq.load(std::memory_order_acquire);
      if ((seq0 & 1u) != 0u || seq0 == 0u) continue;
      SnapshotT tmp{};
      std::memcpy(&tmp, &slot.data, sizeof(SnapshotT));
      std::atomic_thread_fence(std::memory_order_acquire);
      const uint64_t seq1 = slot.seq.load(std::memory_order_acquire);
      if (seq0 == seq1) {
        out = tmp;
        return true;
      }
    }
    return false;
  }

  // Reads the newest completed slot matching (world, track, age), falling back
  // to the immediately preceding slot if the head slot is mid-write.
  bool ReadLatest(uint32_t expected_world_addr,
                  uint32_t expected_track_id,
                  uint64_t now_ns,
                  uint64_t max_age_ns,
                  SnapshotT& out) const {
    if (publish_count_.load(std::memory_order_acquire) == 0u) return false;
    const uint32_t head = published_index_.load(std::memory_order_acquire) & kSlotMask;
    for (uint32_t offset = 0u; offset < 2u; ++offset) {
      SnapshotT tmp{};
      if (!ReadSlotSafe((head - offset) & kSlotMask, tmp)) continue;
      if (!Matches(tmp, expected_world_addr, expected_track_id, now_ns, max_age_ns)) continue;
      out = tmp;
      return true;
    }
    return false;
  }

  // Reads and interpolates between the two most recent matching sim-step
  // snapshots for smooth unlocked 144/240 Hz display pacing.
  bool ReadInterpolated(uint32_t expected_world_addr,
                        uint32_t expected_track_id,
                        uint64_t render_time_ns,
                        uint64_t max_age_ns,
                        SnapshotT& out) const {
    if (publish_count_.load(std::memory_order_acquire) == 0u) return false;
    const uint32_t head = published_index_.load(std::memory_order_acquire) & kSlotMask;
    SnapshotT curr{};
    uint32_t curr_idx = head;
    if (!ReadSlotSafe(head, curr) ||
        !Matches(curr, expected_world_addr, expected_track_id, render_time_ns, max_age_ns)) {
      curr_idx = (head - 1u) & kSlotMask;
      if (!ReadSlotSafe(curr_idx, curr) ||
          !Matches(curr, expected_world_addr, expected_track_id, render_time_ns, max_age_ns)) {
        return false;
      }
    }
    SnapshotT prev{};
    const uint32_t prev_idx = (curr_idx - 1u) & kSlotMask;
    if (publish_count_.load(std::memory_order_acquire) >= 2u &&
        ReadSlotSafe(prev_idx, prev) &&
        prev.valid != 0u &&
        prev.world_addr == curr.world_addr &&
        prev.track_id == curr.track_id &&
        curr.steady_ns > prev.steady_ns &&
        render_time_ns >= prev.steady_ns &&
        render_time_ns < curr.steady_ns) {
      const double span = static_cast<double>(curr.steady_ns - prev.steady_ns);
      const float alpha = static_cast<float>(static_cast<double>(render_time_ns - prev.steady_ns) / span);
      out = InterpolateSnapshots(prev, curr, alpha);
      return true;
    }
    out = curr;
    return true;
  }

  uint64_t publish_count() const { return publish_count_.load(std::memory_order_acquire); }

 private:
  static bool Matches(const SnapshotT& tmp,
                      uint32_t expected_world_addr,
                      uint32_t expected_track_id,
                      uint64_t now_ns,
                      uint64_t max_age_ns) {
    if (tmp.valid == 0u) return false;
    if (expected_world_addr != 0u && tmp.world_addr != expected_world_addr) return false;
    if (expected_track_id != 0u && tmp.track_id != expected_track_id) return false;
    if (max_age_ns > 0u && now_ns >= tmp.steady_ns && (now_ns - tmp.steady_ns) > max_age_ns) {
      return false;
    }
    return true;
  }

  struct Slot {
    std::atomic<uint64_t> seq{0u};
    SnapshotT data{};
  };

  std::array<Slot, kSlotCount> slots_{};
  std::atomic<uint32_t> published_index_{0u};
  std::atomic<uint64_t> publish_count_{0u};
  std::atomic<bool> writer_busy_{false};
};

}  // namespace crimson::native_renderer::forzatech_bridge
