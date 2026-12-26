// g++ -std=c++14 -Wall -Wextra test_sensor_filter.cpp -o test_sensor_filter
#include <cassert>
#include <cstdio>

#include "../esp32/PilahPintar_ESP32/sensor_filter.h"

int main() {
  SensorFilter ao;
  assert(!ao.analogDetected(2050, 2000, true));
  assert(ao.analogDetected(2000, 2000, true));
  assert(ao.analogDetected(2050, 2000, false));
  ao.update(true, 0);
  assert(ao.analogDetected(2050, 2000, true));
  assert(!ao.analogDetected(2081, 2000, true));
  assert(ao.analogDetected(1950, 2000, false));
  assert(!ao.analogDetected(1919, 2000, false));

  SensorFilter inductive, soil;
  assert(!inductive.update(true, 0));
  assert(!inductive.update(true, STATION_MIN_ACTIVE_MS - 1));
  assert(!inductive.update(false, STATION_MIN_ACTIVE_MS));
  assert(!inductive.update(true, 100));
  assert(!soil.update(true, 101));
  assert(inductive.update(true, 100 + STATION_MIN_ACTIVE_MS));
  assert(!soil.update(true, 100 + STATION_MIN_ACTIVE_MS));
  assert(soil.update(true, 101 + STATION_MIN_ACTIVE_MS));

  const uint32_t limit = 100 + ITEM_MAX_MS;
  assert(inductive.update(true, limit));
  assert(!inductive.update(true, limit + 1));
  assert(inductive.stuck);
  assert(!inductive.update(false, limit + 2));
  assert(!inductive.update(true, limit + 2 + ITEM_GAP_MS - 1));
  assert(inductive.stuck);
  const uint32_t clear = limit + 2 + ITEM_GAP_MS;
  assert(!inductive.update(false, clear));
  assert(!inductive.update(true, clear + ITEM_GAP_MS));
  assert(!inductive.stuck);
  assert(inductive.update(true, clear + ITEM_GAP_MS + STATION_MIN_ACTIVE_MS));

  SensorFilter rollover;
  assert(!rollover.update(true, UINT32_MAX - 9));
  assert(!rollover.update(true, STATION_MIN_ACTIVE_MS - 11));
  assert(rollover.update(true, STATION_MIN_ACTIVE_MS - 10));
  puts("Sensor filters passed.");
}
