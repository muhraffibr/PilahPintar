#include "wifi_setup.h"
#include "wifi_profile.h"
#include <Arduino.h>
#include <BLEDevice.h>
#include <BLEServer.h>
#include <Preferences.h>
#include <WiFi.h>
#include <esp32-hal-bt.h>
#include <esp_random.h>

namespace WifiSetup {
namespace {
constexpr char kService[] = "d2886001-44ba-4938-b1d7-189a0373cd61";
constexpr char kNetworks[] = "d2886002-44ba-4938-b1d7-189a0373cd61";
constexpr char kWrite[] = "d2886003-44ba-4938-b1d7-189a0373cd61";
constexpr char kResult[] = "d2886004-44ba-4938-b1d7-189a0373cd61";
constexpr uint8_t kBoot = 0;
Profile saved = {};

enum class Action { Invalid, Save, Reset };
struct Request { Action action; Profile profile; };
QueueHandle_t requests = nullptr;

// Only DisplayOnly pairing is supported. Never auto-confirm a number or
// supply the BLE library's example PIN for an unexpected pairing method.
class Pairing : public BLESecurityCallbacks {
  bool onSecurityRequest() override { return true; }
  bool onConfirmPIN(uint32_t) override { return false; }
  void onPassKeyNotify(uint32_t) override {}
  uint32_t onPassKeyRequest() override { return BLESecurity::getPassKey(); }
};

class Credentials : public BLECharacteristicCallbacks {
  void onWrite(BLECharacteristic *c) override {
    // GATT requires authenticated encryption before invoking this callback.
    Request r = {};
    const auto *bytes = c->getData();
    const size_t size = c->getLength();
    if (size == 1 && bytes[0] == 0) r.action = Action::Reset;
    else if (decode(bytes, size, r.profile)) r.action = Action::Save;
    c->setValue("");
    xQueueSend(requests, &r, 0);
  }
};

String scan() {
  String networks;
  const int count = WiFi.scanNetworks();
  for (int i = 0; i < count; ++i) {
    const auto type = WiFi.encryptionType(i);
    if (type != WIFI_AUTH_WPA2_PSK && type != WIFI_AUTH_WPA_WPA2_PSK &&
        type != WIFI_AUTH_WPA2_WPA3_PSK) continue;
    const String name = WiFi.SSID(i);
    if (!name.length() || name.indexOf('\n') >= 0 || name.indexOf('\r') >= 0 ||
        networks.length() + name.length() + 1 > 175) continue;
    networks += name + "\n";
  }
  WiFi.scanDelete();
  return networks;
}

void configure(Preferences &store) {
  // Separate mode avoids competing with the TLS connection for heap.
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(false);
  String networks = scan();
  char name[24];
  snprintf(name, sizeof name, "PilahPintar-%04X", (unsigned)(ESP.getEfuseMac() >> 32) & 0xffff);
  requests = xQueueCreate(1, sizeof(Request));
  if (!requests || !BLEDevice::init(name)) return;
  const uint32_t pin = 100000 + esp_random() % 900000;
  if (store.isKey("pair-pin")) store.remove("pair-pin");
  BLEDevice::setMTU(200);
  BLESecurity security;
  security.setPassKey(true, pin);
  security.setCapability(ESP_IO_CAP_OUT);
  security.setAuthenticationMode(true, true, true);
  BLEDevice::setSecurityCallbacks(new Pairing());
  auto *server = BLEDevice::createServer();
  server->advertiseOnDisconnect(true);
  auto *service = server->createService(kService);
  auto *list = service->createCharacteristic(kNetworks, BLECharacteristic::PROPERTY_READ);
  auto *write = service->createCharacteristic(kWrite, BLECharacteristic::PROPERTY_WRITE);
  auto *result = service->createCharacteristic(kResult, BLECharacteristic::PROPERTY_READ);
  list->setAccessPermissions(ESP_GATT_PERM_READ_ENC_MITM);
  write->setAccessPermissions(ESP_GATT_PERM_WRITE_ENC_MITM);
  result->setAccessPermissions(ESP_GATT_PERM_READ_ENC_MITM);
  list->setValue(networks.length() ? networks : String("\n"));
  write->setCallbacks(new Credentials());
  result->setValue("READY");
  service->start();
  auto *adv = BLEDevice::getAdvertising();
  BLEAdvertisementData data, response;
  data.setFlags(0x06);
  data.setCompleteServices(BLEUUID(kService));
  response.setName(name);
  adv->setAdvertisementData(data);
  adv->setScanResponseData(response);
  BLEDevice::startAdvertising();
  Serial.printf("[SETUP] %s | PIN Android: %06lu | 3 menit\n", name, (unsigned long)pin);
  const uint32_t start = millis();
  while (millis() - start < 180000) {
    Request r;
    if (!xQueueReceive(requests, &r, pdMS_TO_TICKS(100))) continue;
    if (r.action == Action::Invalid) {
      result->setValue("INVALID");
      continue;
    }
    result->setValue("TEST");
    if (r.action == Action::Reset) {
      if (store.isKey("profile") && !store.remove("profile")) {
        result->setValue("STORAGE");
        continue;
      }
      result->setValue("RESET");
    } else {
      WiFi.disconnect();
      delay(150);
      WiFi.begin(r.profile.ssid, r.profile.pass);
      const uint32_t attempt = millis();
      while (millis() - attempt < 20000 && WiFi.status() != WL_CONNECTED) delay(100);
      if (WiFi.status() != WL_CONNECTED || WiFi.SSID() != r.profile.ssid) {
        WiFi.disconnect();
        result->setValue("FAILED");
        continue;
      }
      if (store.putBytes("profile", &r.profile, sizeof r.profile) != sizeof r.profile) {
        result->setValue("STORAGE");
        continue;
      }
      result->setValue("OK");
    }
    delay(4500);  // allow the phone to read the acknowledgement before reboot
    return;
  }
}
}  // namespace

void begin() {
  WiFi.persistent(false);
  pinMode(kBoot, INPUT_PULLUP);
  Serial.println("[SETUP] Untuk atur Wi-Fi, tekan BOOT selama 1 detik sekarang.");
  const uint32_t start = millis();
  uint32_t released = start;
  bool setup = false;
  while (millis() - start < 3000) {
    if (digitalRead(kBoot) == HIGH) released = millis();
    else if (millis() - released >= 900) { setup = true; break; }
    delay(20);
  }
  Preferences store;
  if (!store.begin("pp-wifi", false)) {
    btMemRelease(BT_MODE_BLE);
    Serial.println("[WIFI] NVS tidak tersedia, pakai konfigurasi firmware");
    return;
  }
  if (setup) {
    Serial.println("[SETUP] Lepas BOOT. Memindai Wi-Fi...");
    configure(store);
    store.end();
    Serial.println("[SETUP] Mulai ulang ke mode normal");
    while (digitalRead(kBoot) == LOW) delay(100);
    ESP.restart();
  }
  // No BLE is needed while sorting. Reclaim its RAM for the TLS client.
  btMemRelease(BT_MODE_BLE);
  if (store.getBytesLength("profile") == sizeof saved) {
    store.getBytes("profile", &saved, sizeof saved);
    if (!valid(saved)) saved = {};
  }
  store.end();
}

bool hasOverride() { return saved.ssid[0] != 0; }
const char *ssid() { return saved.ssid; }
void connect() { WiFi.begin(saved.ssid, saved.pass); }
}  // namespace WifiSetup
