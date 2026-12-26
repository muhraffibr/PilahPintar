#pragma once
#include <WiFi.h>
#include <esp_eap_client.h>

// Sertifikat resmi Telkom-CA-Radius dari IT Service Desk Telkom University.
// https://servicedesk.telkomuniversity.ac.id/faq/informasi-terkait-penggunaan-dan-panduan-kendala-tel-u-connect-tune/
static const char teluCA[] = R"PEM(-----BEGIN CERTIFICATE-----
MIIFCzCCA/OgAwIBAgIUBO9GNJrm/y93PzDuXdBwY16og7MwDQYJKoZIhvcNAQEL
BQAwgZgxCzAJBgNVBAYTAklEMRMwEQYDVQQIDApKYXdhIEJhcmF0MRAwDgYDVQQH
DAdCYW5kdW5nMRowGAYDVQQKDBFUZWxrb20gVW5pdmVyc2l0eTErMCkGCSqGSIb3
DQEJARYcYWRtaW5AdGVsa29tdW5pdmVyc2l0eS5hYy5pZDEZMBcGA1UEAwwQVGVs
a29tLUNBLVJhZGl1czAgFw0yNjAyMDMwODU0MjlaGA8yMTI2MDExMDA4NTQyOVow
gZgxCzAJBgNVBAYTAklEMRMwEQYDVQQIDApKYXdhIEJhcmF0MRAwDgYDVQQHDAdC
YW5kdW5nMRowGAYDVQQKDBFUZWxrb20gVW5pdmVyc2l0eTErMCkGCSqGSIb3DQEJ
ARYcYWRtaW5AdGVsa29tdW5pdmVyc2l0eS5hYy5pZDEZMBcGA1UEAwwQVGVsa29t
LUNBLVJhZGl1czCCASIwDQYJKoZIhvcNAQEBBQADggEPADCCAQoCggEBAOw1pnAr
IMMlWJEreyh2Bpe2T9uYBKs5lalVrLllN07rINH+UB3mN3XOfm0f2aW0EhC5fhjf
CJFW+gNg8Rc8v/5QfXN7hdLMaW8fzq7w0TInIQKegI+djOKgKIR+pOQTVhMOYGDc
CH4o3dEaCFLYUXl1wkOG7/mX+X7s96eJ62LwAHUkZW93hX+9rrdI8P6STYY/hNhL
ODGCPUwa61tnH93P25crdJnL94sQmazuggYvFRgNBxjhlOEQl1NcCu5x/cv1q9hz
4y1p1PCUR/TjV/plNEDX7YvYhAAaEdxQS/k65j5kEhN3PqG41pz5AWscHPos3X/i
z5yNiF8GoU5W6YECAwEAAaOCAUcwggFDMB0GA1UdDgQWBBSYtKamE4nbDvsRkMkd
ataeglHRZTCB2AYDVR0jBIHQMIHNgBSYtKamE4nbDvsRkMkdataeglHRZaGBnqSB
mzCBmDELMAkGA1UEBhMCSUQxEzARBgNVBAgMCkphd2EgQmFyYXQxEDAOBgNVBAcM
B0JhbmR1bmcxGjAYBgNVBAoMEVRlbGtvbSBVbml2ZXJzaXR5MSswKQYJKoZIhvcN
AQkBFhxhZG1pbkB0ZWxrb211bml2ZXJzaXR5LmFjLmlkMRkwFwYDVQQDDBBUZWxr
b20tQ0EtUmFkaXVzghQE70Y0mub/L3c/MO5d0HBjXqiDszAPBgNVHRMBAf8EBTAD
AQH/MDYGA1UdHwQvMC0wK6ApoCeGJWh0dHA6Ly93d3cuZXhhbXBsZS5vcmcvZXhh
bXBsZV9jYS5jcmwwDQYJKoZIhvcNAQELBQADggEBALiclVDf65qpPa+8aw+ZqrTK
GU7vFaB81W8w/BGqDPNjklAowrMofJ7U7VwuqqWFdnyCDYDVon6Ty7T7ET2rdh9t
5PAnxJvMjF69n+MRMfGueuqhuj+wssRnyUmwn2NS8BIDDrGl4S7HPVb9ulwZ3QIi
TYwvYGvqubx7FrLu8GfsiIJYHAlvhuxhqkxhLbltyXjiZ+9bnXMwOO0HsyENRHv6
0Ymj7VEQ41XmOIeUUYaeruvhG39lGybqxo602F8fCzUvoRGrbS2dU/Sbbowc+2hL
pc8VRWURt2HI4Oe+dvdL92VwKhVmLSP55KkR01/kd3OI70C25lDUJc17wUT7n14=
-----END CERTIFICATE-----
)PEM";

// secrets.h lama tanpa EAP tetap bisa dipakai untuk hotspot pribadi.
#ifndef WIFI_EAP_USERNAME
#define WIFI_EAP_USERNAME ""
#define WIFI_EAP_PASSWORD ""
#define WIFI_EAP_SSID "TelU-Connect"
#endif

constexpr bool useCampusWifi = WIFI_EAP_USERNAME[0] != 0;
constexpr const char *targetSsid = useCampusWifi ? WIFI_EAP_SSID : WIFI_SSID;

inline void connectConfiguredWifi() {
  Serial.printf("[WIFI] menyambung ke %s (%s)\n", targetSsid, useCampusWifi ? "PEAP" : "personal");
  if (!useCampusWifi) {
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
    return;
  }
  if (!WIFI_EAP_PASSWORD[0]) {
    Serial.println("[WIFI] kata sandi SSO kosong");
    return;
  }
  if (esp_eap_client_set_ca_cert(reinterpret_cast<const unsigned char *>(teluCA), sizeof(teluCA)) != ESP_OK ||
      esp_eap_client_set_domain_name("radius.telkomuniversity.ac.id") != ESP_OK) {
    Serial.println("[WIFI] gagal menyiapkan verifikasi RADIUS");
    return;
  }
  WiFi.begin(WIFI_EAP_SSID, WPA2_AUTH_PEAP, WIFI_EAP_USERNAME, WIFI_EAP_USERNAME, WIFI_EAP_PASSWORD);
}
