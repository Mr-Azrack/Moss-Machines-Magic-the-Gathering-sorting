#pragma once
#include <stdint.h>
#include <math.h>

// Finite-distance, symmetric step-rate ramp. Each band approximates
// v^2 = v0^2 + 2*a*s; conservative rounding never shortens a pulse.
// The first/last step run at the start rate. Short moves are triangular.
struct MotionRamp {
  static const uint8_t BANDS = 32;
  uint16_t halfUs[BANDS + 1];
  uint32_t bandSteps;

  void configure(uint16_t startUs, uint16_t cruiseUs, uint32_t rampSteps) {
    if (startUs < cruiseUs) startUs = cruiseUs;
    bandSteps = (rampSteps + BANDS - 1U) / BANDS;
    if (!bandSteps) bandSteps = 1;
    const float v0 = 1.0f / startUs;
    const float v1 = 1.0f / cruiseUs;
    for (uint8_t b = 0; b <= BANDS; ++b) {
      float v2 = v0*v0 + (v1*v1 - v0*v0) * (float)b / BANDS;
      uint16_t d = (uint16_t)ceilf(1.0f / sqrtf(v2));
      if (d < cruiseUs) d = cruiseUs;
      if (d > startUs) d = startUs;
      halfUs[b] = d;
    }
    halfUs[0] = startUs;
    halfUs[BANDS] = cruiseUs;
  }

  uint16_t delayAt(uint32_t index, uint32_t total, uint32_t slowTail = 0) const {
    if (index >= total || slowTail >= total || index >= total - slowTail)
      return halfUs[0];
    uint32_t remaining = total - slowTail - 1U - index;
    uint32_t edge = index < remaining ? index : remaining;
    uint32_t band = edge / bandSteps;
    if (band > BANDS) band = BANDS;
    return halfUs[band];
  }
};

// Integer DDA. Each tick emits zero or one step per axis; the major axis
// always steps. Reverse phase replays the outbound pulse masks backwards.
struct CoordinatedXY {
  uint32_t x, y, ticks, ax, ay;
  CoordinatedXY(uint32_t nx, uint32_t ny, bool reverse)
      : x(nx), y(ny), ticks(nx > ny ? nx : ny),
        ax(reverse && ticks ? ticks - 1U : 0U),
        ay(reverse && ticks ? ticks - 1U : 0U) {}
  uint8_t next() {
    if (!ticks) return 0;
    uint8_t mask = 0;
    ax += x;
    ay += y;
    if (ax >= ticks) { ax -= ticks; mask |= 1U; }
    if (ay >= ticks) { ay -= ticks; mask |= 2U; }
    return mask;
  }
};
