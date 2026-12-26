#pragma once

#include <stdint.h>
#include "config.h"

struct PusherConfig {
  uint16_t forwardUs;
  uint16_t pushMs;
  uint16_t returnMs;
};

// Satu siklus engkol tanpa memblokir pembacaan sensor. Pulsa 0 berarti lepas PWM.
struct PusherMotion {
  enum class Phase { Idle, Push, Pause, Return, Stop, Jog };
  Phase phase = Phase::Idle;
  uint32_t startMs = 0;
  uint32_t durationMs = 0;
  uint32_t remainingMs = 0;  // hanya waktu mundur yang tertunda setelah E-stop

  bool running() const { return phase != Phase::Idle; }

  void start(const PusherConfig &cfg, uint32_t nowMs, uint16_t jogMs = 0) {
    startMs = nowMs;
    if (remainingMs) {
      phase = Phase::Return;
      durationMs = remainingMs;
      remainingMs = 0;
    } else {
      phase = jogMs ? Phase::Jog : Phase::Push;
      durationMs = jogMs ? jogMs : cfg.pushMs;
    }
  }

  uint16_t pulseUs(const PusherConfig &cfg) const {
    if (phase == Phase::Idle) return 0;
    if (phase == Phase::Push || phase == Phase::Jog) return cfg.forwardUs;
    if (phase == Phase::Return) return 2 * SERVO_NEUTRAL_US - cfg.forwardUs;
    return SERVO_NEUTRAL_US;
  }

  // true bila pulsa perlu diperbarui.
  bool update(const PusherConfig &cfg, uint32_t nowMs) {
    if (!running() || nowMs - startMs < durationMs) return false;
    startMs = nowMs;
    switch (phase) {
      case Phase::Push:
        phase = Phase::Pause;
        durationMs = SERVO_REVERSE_PAUSE_MS;
        break;
      case Phase::Pause:
        phase = Phase::Return;
        durationMs = cfg.returnMs;
        break;
      case Phase::Return:
      case Phase::Jog:
        phase = Phase::Stop;
        durationMs = SERVO_STOP_MS;
        break;
      case Phase::Stop:
        phase = Phase::Idle;
        break;
      case Phase::Idle: return false;
    }
    return true;
  }

  void interrupt(const PusherConfig &cfg, uint32_t nowMs) {
    const uint32_t elapsed = nowMs - startMs;
    if (phase == Phase::Push) {
      // Kecepatan maju dan mundur bisa berbeda. Tarik hanya sejauh yang ditempuh.
      remainingMs = elapsed >= durationMs ? cfg.returnMs
          : (elapsed * cfg.returnMs + durationMs / 2) / durationMs;
    } else if (phase == Phase::Pause) {
      remainingMs = cfg.returnMs;
    } else if (phase == Phase::Return) {
      remainingMs = elapsed < durationMs ? durationMs - elapsed : 0;
    }
    // Jog ($GES) adalah koreksi manual titik awal, bukan siklus dorong.
    phase = Phase::Idle;
  }
};
