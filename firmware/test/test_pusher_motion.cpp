// g++ -std=c++14 -Wall -Wextra test_pusher_motion.cpp -o test_pusher_motion
#include <cassert>
#include <cstdio>

#include "../esp32/PilahPintar_ESP32/pusher_motion.h"

int main() {
  // Durasi berbeda agar tes menangkap salah hitung saat E-stop.
  const PusherConfig cfg = {2000, 500, 600};
  PusherMotion m;
  assert(!m.running() && m.pulseUs(cfg) == 0);
  const uint32_t start = UINT32_MAX - 200;
  m.start(cfg, start);
  assert(m.pulseUs(cfg) == 2000);
  assert(!m.update(cfg, start + 499));
  assert(m.update(cfg, start + 500) && m.pulseUs(cfg) == SERVO_NEUTRAL_US);
  const uint32_t reverse = start + 500 + SERVO_REVERSE_PAUSE_MS;
  assert(!m.update(cfg, reverse - 1));
  assert(m.update(cfg, reverse) && m.pulseUs(cfg) == 1000);
  assert(!m.update(cfg, reverse + 599));
  assert(m.update(cfg, reverse + 600) && m.pulseUs(cfg) == SERVO_NEUTRAL_US);
  assert(m.update(cfg, reverse + 600 + SERVO_STOP_MS));
  assert(!m.running() && m.pulseUs(cfg) == 0 && !m.remainingMs);

  // Berhenti saat maju separuh, pulihkan hanya separuh waktu mundur.
  m.start(cfg, 0);
  m.interrupt(cfg, 250);
  assert(!m.running() && m.remainingMs == 300 && m.pulseUs(cfg) == 0);
  assert(!m.update(cfg, 1000));
  m.start(cfg, 2000);
  assert(m.pulseUs(cfg) == 1000);
  m.interrupt(cfg, 2100);
  assert(m.remainingMs == 200);
  m.start(cfg, 3000);
  assert(m.pulseUs(cfg) == 1000 && !m.update(cfg, 3199));
  assert(m.update(cfg, 3200) && m.pulseUs(cfg) == SERVO_NEUTRAL_US);
  m.interrupt(cfg, 3201);
  assert(!m.remainingMs);

  // Berhenti di ujung gerakan maju, lalu saat mundur.
  m.start(cfg, 0);
  assert(m.update(cfg, 500));
  m.interrupt(cfg, 501);
  assert(m.remainingMs == 600);
  m.start(cfg, 1000);
  assert(m.pulseUs(cfg) == 1000);
  m.interrupt(cfg, 1450);
  assert(m.remainingMs == 150);
  m.start(cfg, 2000);
  m.interrupt(cfg, 2150);
  assert(!m.remainingMs);

  // Arah pemasangan terbalik dan koreksi manual tanpa gerak balik.
  const PusherConfig flipped = {1000, 500, 500};
  m.start(flipped, 0);
  assert(m.pulseUs(flipped) == 1000);
  assert(m.update(flipped, 500));
  assert(m.update(flipped, 500 + SERVO_REVERSE_PAUSE_MS));
  assert(m.pulseUs(flipped) == 2000);
  m.interrupt(flipped, 1000 + SERVO_REVERSE_PAUSE_MS);
  m.start(cfg, 0, 50);
  assert(m.pulseUs(cfg) == 2000);
  assert(m.update(cfg, 50) && m.pulseUs(cfg) == SERVO_NEUTRAL_US);
  assert(m.update(cfg, 50 + SERVO_STOP_MS) && !m.running());
  puts("Pusher motion passed.");
}
