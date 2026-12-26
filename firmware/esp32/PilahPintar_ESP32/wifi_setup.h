#pragma once

// Called exclusively during boot, before the actuator and Firebase tasks start.
namespace WifiSetup {
void begin();
bool hasOverride();
const char *ssid();
void connect();
}
