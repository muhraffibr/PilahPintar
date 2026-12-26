#include "config.h"

#include "bin_sensors.h"

namespace BinSensors {
namespace {

struct Bin {
  const char *key;
  uint8_t trig;
  uint8_t echo;
  float percent;
  float lastCm;
};

Bin bins[kCount] = {
    {"organik", BIN_ORGANIK_TRIG, BIN_ORGANIK_ECHO, NAN, -1},
    {"recyclable", BIN_RECYCLABLE_TRIG, BIN_RECYCLABLE_ECHO, NAN, -1},
    {"logam", BIN_LOGAM_TRIG, BIN_LOGAM_ECHO, NAN, -1},
    {"anorganik", BIN_ANORGANIK_TRIG, BIN_ANORGANIK_ECHO, NAN, -1},
};

portMUX_TYPE binMux = portMUX_INITIALIZER_UNLOCKED;

// Satu pengukuran (cm), -1 jika tidak ada pantulan.
float pingCm(uint8_t trig, uint8_t echo) {
  digitalWrite(trig, LOW);
  delayMicroseconds(2);
  digitalWrite(trig, HIGH);
  delayMicroseconds(10);
  digitalWrite(trig, LOW);
  const unsigned long us = pulseIn(echo, HIGH, 12000UL);  // maks ±2 m, cukup untuk tempat sampah
  if (us == 0) return -1;
  return us * 0.0343f / 2.0f;
}

float filteredDistance(const float *samples, uint8_t count) {
  if (count < 2) return -1;
  float a = samples[0], b = samples[1];
  if (count == 2) {
    if (fabsf(a - b) > BIN_PAIR_TOLERANCE_CM) return -1;
    return (a + b) / 2.0f;
  }
  float c = samples[2];
  if (a > b) { float t = a; a = b; b = t; }
  if (b > c) { float t = b; b = c; c = t; }
  if (a > b) { float t = a; a = b; b = t; }
  // Buang tiga pantulan yang semuanya saling berjauhan.
  if (b - a > BIN_PAIR_TOLERANCE_CM && c - b > BIN_PAIR_TOLERANCE_CM) return -1;
  return b;
}

float capacity(float cm, float previous) {
  if (cm < BIN_MIN_VALID_CM) return NAN;
  const float pct = (BIN_EMPTY_DISTANCE_CM - cm) /
                    (BIN_EMPTY_DISTANCE_CM - BIN_FULL_DISTANCE_CM) * 100.0f;
  const float measured = constrain(pct, 0.0f, 100.0f);
  if (isnan(previous) || fabsf(measured - previous) >= BIN_JUMP_PCT) return measured;
  return previous * 0.6f + measured * 0.4f;
}

}  // namespace

void begin() {
  for (auto &bin : bins) {
    pinMode(bin.trig, OUTPUT);
    digitalWrite(bin.trig, LOW);
    pinMode(bin.echo, INPUT);
  }
}

void update() {
  static uint8_t index = 0, attempts = 0, valid = 0;
  static float samples[3];
  static uint32_t startedMs = 0, lastPingMs = 0;

  // Beri waktu gema mereda tanpa menahan UART dan STOP di loop().
  const uint32_t now = millis();
  if (now - lastPingMs < BIN_PING_INTERVAL_MS) return;
  if (attempts == 0) {
    if (now - startedMs < BIN_MEASURE_INTERVAL_MS) return;
    startedMs = now;
  }
  Bin &bin = bins[index];
  const float cm = pingCm(bin.trig, bin.echo);
  lastPingMs = millis();
  if (cm >= BIN_MIN_VALID_CM && cm <= BIN_EMPTY_DISTANCE_CM + BIN_PAIR_TOLERANCE_CM) {
    samples[valid++] = cm;
  }
  if (++attempts < 3) return;

  bin.lastCm = filteredDistance(samples, valid);
  const float pct = capacity(bin.lastCm, bin.percent);
  portENTER_CRITICAL(&binMux);
  bin.percent = pct;
  portEXIT_CRITICAL(&binMux);
  attempts = 0;
  valid = 0;
  index = (index + 1) % kCount;
}

const char *key(uint8_t i) { return bins[i].key; }

float percent(uint8_t i) {
  portENTER_CRITICAL(&binMux);
  const float value = bins[i].percent;
  portEXIT_CRITICAL(&binMux);
  return value;
}

float lastDistanceCm(uint8_t i) { return bins[i].lastCm; }

}  // namespace BinSensors
