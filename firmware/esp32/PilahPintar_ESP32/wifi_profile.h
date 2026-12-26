#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace WifiSetup {
// Frame: one SSID length byte, then UTF-8 SSID and passphrase. A single
// zero byte is the authenticated command to restore the compiled profile.
struct Profile {
  char ssid[33];
  char pass[64];
};

inline bool valid(const Profile &p) {
  return p.ssid[0] != 0 && p.ssid[32] == 0 && p.pass[63] == 0 && strlen(p.pass) >= 8;
}

inline bool decode(const uint8_t *bytes, size_t size, Profile &p) {
  p = {};
  if (!size || size > 96) return false;
  const size_t n = bytes[0];
  if (!n || n > 32 || size < 1 + n + 8 || size > 1 + n + 63 ||
      memchr(bytes + 1, 0, size - 1)) return false;
  memcpy(p.ssid, bytes + 1, n);
  memcpy(p.pass, bytes + 1 + n, size - 1 - n);
  return true;
}
}  // namespace WifiSetup
