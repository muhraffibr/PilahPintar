#include "../esp32/PilahPintar_ESP32/wifi_profile.h"
#include <assert.h>

int main() {
  WifiSetup::Profile p = {};
  uint8_t frame[97];
  memset(frame, 'x', sizeof frame);
  frame[0] = 32;
  assert(WifiSetup::decode(frame, 96, p) && WifiSetup::valid(p));
  assert(strlen(p.ssid) == 32 && strlen(p.pass) == 63);
  assert(!WifiSetup::decode(frame, 97, p));
  assert(!WifiSetup::decode(frame, 40, p));
  assert(!WifiSetup::decode(frame, 0, p));
  frame[0] = 33;
  assert(!WifiSetup::decode(frame, 42, p));
  frame[0] = 1;
  assert(WifiSetup::decode(frame, 10, p));
  frame[8] = 0;
  assert(!WifiSetup::decode(frame, 10, p));
  frame[0] = 0;
  assert(!WifiSetup::decode(frame, 1, p));
  return 0;
}
