#pragma once

#include <array>
#include <cmath>

namespace crimson::camera {

using Tuning = std::array<float, 14>;

struct Offset {
  float authored = 0, written = 0;
  bool initialized = false;

  float Apply(float current, float offset) {
    if (!initialized || current != written) authored = current;
    initialized = true;
    written = authored + offset;
    return written;
  }
};

inline Tuning Adjust(Tuning stock, float height, float distance, float fov, float stiffness) {
  stock[0] += height;
  stock[3] += height;
  stock[4] += height;
  stock[1] += distance;
  stock[7] *= fov;
  stock[8] *= stiffness;
  stock[9] *= std::sqrt(stiffness);
  stock[12] *= stiffness;
  stock[13] *= std::sqrt(stiffness);
  return stock;
}

}  // namespace crimson::camera
