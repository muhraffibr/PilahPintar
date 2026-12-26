#pragma once

#include <stdint.h>
#include "config.h"

// Satu filter per kanal. Pulsa terpisah tidak boleh dijumlahkan.
struct SensorFilter {
  bool active = false;
  bool stuck = false;
  uint32_t changedMs = 0;

  // Pita histeresis di sisi pelepasan mencegah bolak-balik dekat ambang AO.
  bool analogDetected(int raw, int threshold, bool below) const {
    const int margin = active ? 80 : 0;
    return below ? raw <= threshold + margin : raw >= threshold - margin;
  }

  bool update(bool detected, uint32_t nowMs) {
    if (!active && nowMs - changedMs >= ITEM_GAP_MS) stuck = false;
    if (detected != active) {
      active = detected;
      changedMs = nowMs;
    }
    if (!active) return false;
    const uint32_t elapsed = nowMs - changedMs;
    if (elapsed > ITEM_MAX_MS) stuck = true;
    return !stuck && elapsed >= STATION_MIN_ACTIVE_MS;
  }
};
