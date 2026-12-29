#pragma once

#include "telemetry/forza_dash.h"

namespace crimson::telemetry {

bool Wanted();
bool MovingOnly();
void Send(const CarSample& sample);

}  // namespace crimson::telemetry
