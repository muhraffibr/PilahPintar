/*
 * ============================================================================
 *  PilahPintar — ESP32 (master UART dan gateway IoT)
 * ============================================================================
 *  Tugas ESP32:
 *   1. Memilah sampah di zona sensor konveyor bawah (sorter.cpp, task FreeRTOS
 *      di core 1): Sharp IR, LDR + laser, induktif, dan soil moisture
 *      -> 3 servo pendorong (bergiliran)
 *   2. Membaca kapasitas 4 tempat sampah (ultrasonik)      -> bins/<kategori>
 *   3. Melaporkan setiap item yang selesai dipilah          -> sortings/<pushId>
 *   4. Mengirim heartbeat status sistem tiap 5 detik        -> system_status
 *   5. Membaca perintah START/STOP dari aplikasi            <- commands/latest
 *      dan meneruskannya ke STM32 lewat UART.
 *
 *  Pembagian task (lihat config.h):
 *   - sorter   : pemilah, 5 ms.
 *   - loop()   : UART/$PING ke STM32, Serial Monitor, ultrasonik. Tidak boleh
 *                memanggil firebase.* atau fungsi lain yang menunggu jaringan:
 *                tanpa $PING selama 5 detik STM32 menghentikan konveyor.
 *   - network  : Wi-Fi dan semua request HTTPS (boleh memblok lama).
 *  loop() dan network hanya bertukar data lewat antrean FreeRTOS dan salinan
 *  status (publishState / readState).
 *
 *  Board   : ESP32 Dev Module (ESP32-DevKitC V4 / WROOM-32U)
 *  Library : ArduinoJson 7.x (Benoit Blanchon),
 *            ESP32Servo (Kevin Harrington) — semua dari Library Manager
 *  Setup   : salin secrets.example.h -> secrets.h, isi Wi-Fi & Firebase.
 *
 *  Perintah Serial Monitor (115200, Newline):
 *    $CMD,START / $CMD,STOP  kendali langsung STM32 tanpa Firebase
 *    $PING                minta status STM32
 *    $CAL,ON / $CAL,OFF  mode kalibrasi sensor pemilah
 *    $TES,0 / 1 / 2      uji organik / logam / recyclable: 0° -> ~180° -> ~0°
 *    $GES,<0..2>,<ms>    putar sebentar untuk meluruskan pendorong (servo 360°)
 *    $SIM,ON / $SIM,OFF  "STM32 virtual" untuk uji tanpa STM32
 *
 *  Protokol UART ke STM32 (detail: pp_protocol.h & firmware/README.md):
 *    ESP32 -> STM32 : $CMD,START   $CMD,STOP   $PING
 *    STM32 -> ESP32 : $ACK,<cmd>   $NAK,<cmd>,<alasan>  (alasan diteruskan ke
 *                                                         commands/latest/reason)
 *                     $STS,<RUN|STOP>,<kode_gangguan>     (tiap 1 detik)
 *                     $SRT,<kategori>,<OK|FAIL>[,<item>]  (opsional)
 * ============================================================================
 */
#include "config.h"

#include <ArduinoJson.h>
#include "campus_wifi.h"
#include "wifi_setup.h"
#include <sys/time.h>
#include <time.h>

#include "bin_sensors.h"
#include "firebase_rtdb.h"
#include "pp_protocol.h"
#include "sorter.h"

// Kategori — HARUS sama dengan aplikasi (lib/models/waste_category.dart).
const char *const KATEGORI_ORGANIK = "organik";
const char *const KATEGORI_RECYCLABLE = "recyclable";
const char *const KATEGORI_LOGAM = "logam";
const char *const KATEGORI_ANORGANIK = "anorganik";

HardwareSerial StmSerial(2);
FirebaseRtdb firebase;
pp_reader_t stmReader;
pp_reader_t usbReader;
#if DEBUG_INJECT_FROM_USB
// "STM32 virtual": ketik $SIM,ON di Serial Monitor agar ESP32 membalas
// perintah seolah STM32 tersambung (uji tanpa STM32).
bool virtualStm = false;
bool virtualRunning = false;
uint32_t lastVirtualStsMs = 0;
#endif

void handleStmMessage(const pp_msg_t &m);

// ---------------------------------------------------------------------------
// State perangkat (dikirim ke system_status)
// ---------------------------------------------------------------------------
// "dev" hanya dibaca/ditulis loop(). Task jaringan memakai salinannya.
struct DeviceState {
  bool systemOn = false;         // sistem pemilah dijalankan (START diterima)
  bool conveyorRunning = false;  // dilaporkan STM32 lewat $STS
  uint8_t faultCode = 0;         // dilaporkan STM32 lewat $STS
  bool stmOnline = false;
  uint32_t lastStmMs = 0;
} dev;

DeviceState sharedDev;       // salinan untuk task jaringan, dijaga stateMux
bool heartbeatDue = false;   // dijaga stateMux: status berubah, kirim segera
bool stateChanged = false;   // milik loop(), diteruskan oleh publishState()
portMUX_TYPE stateMux = portMUX_INITIALIZER_UNLOCKED;

// Perintah yang menunggu balasan STM32 (milik loop()).
struct PendingCommand {
  bool active = false;
  bool waitHoming = false;  // START belum dikirim, menunggu pendorong mundur
  char code[8] = "";
  uint32_t sentMs = 0;
  uint64_t issuedAt = 0;  // waktu server saat aplikasi menulis perintah
} pending;

// Task jaringan -> loop(): perintah aplikasi untuk diteruskan ke STM32.
struct AppCommand {
  char code[8];
  uint64_t issuedAt;
};
// loop() -> task jaringan: hasil perintah untuk ditulis ke commands/latest.
struct CommandResult {
  char code[8];
  bool ok;
  char reason[24];  // "" = tidak ada
  uint64_t issuedAt;
  uint32_t atMs;
};
QueueHandle_t commandQueue = nullptr;
QueueHandle_t resultQueue = nullptr;

// Milik task jaringan.
AppCommand lastHandled = {};
bool commandPolledOnce = false;
uint32_t lastGoodCommandPollMs = 0;

int almostFullThreshold = 70;
int fullThreshold = 90;

// Antrean laporan pemilahan — tidak hilang saat Wi-Fi putus sebentar.
// loop() mengisi, task jaringan mengambil satu per satu ke "sending" dan
// memegangnya sampai tersimpan di Firebase.
struct SortEvent {
  char category[12];
  char item[24];
  bool ok;
  uint64_t timestampMs;  // 0 = pakai waktu server
};
QueueHandle_t sortQueue = nullptr;
SortEvent sending;
volatile bool hasSending = false;
volatile bool firebaseReady = false;  // ditulis task jaringan, untuk printStatus()
TaskHandle_t networkTaskHandle = nullptr;

uint32_t bootMs = 0;
uint32_t lastHeartbeatMs = 0;
uint32_t lastCommandPollMs = 0;
uint32_t lastBinReportMs = 0;
uint32_t lastSettingsPollMs = 0;
uint32_t lastPingMs = 0;
bool printNextStatus = false;
uint32_t lastSortAttemptMs = 0;
uint32_t lastWifiAttemptMs = 0;
bool settingsLoaded = false;
float lastReportedPct[BinSensors::kCount] = {-100, -100, -100, -100};

// ---------------------------------------------------------------------------
// Utilitas
// ---------------------------------------------------------------------------

// Jangan pakai jam sementara untuk menilai usia perintah atau laporan.
static volatile bool provisionalClock = false;
uint64_t epochMs() {
  struct timeval tv;
  gettimeofday(&tv, nullptr);
  if (provisionalClock || tv.tv_sec < 1700000000) return 0;
  return (uint64_t)tv.tv_sec * 1000ULL + tv.tv_usec / 1000;
}

bool isCategory(const char *s) {
  return strcmp(s, KATEGORI_ORGANIK) == 0 || strcmp(s, KATEGORI_RECYCLABLE) == 0 ||
         strcmp(s, KATEGORI_LOGAM) == 0 || strcmp(s, KATEGORI_ANORGANIK) == 0;
}

const char *binStatus(float pct) {
  if (pct >= fullThreshold) return "FULL";
  if (pct >= almostFullThreshold) return "ALMOST_FULL";
  return "NORMAL";
}

// Teks gangguan untuk system_status.error ("" = normal).
const char *faultText(const DeviceState &state) {
  if (!state.stmOnline) return "STM32 tidak merespons (periksa kabel UART)";
  switch (state.faultCode) {
    case 0: return "";
    case 1: return "Motor konveyor overcurrent";
    case 2: return "Konveyor macet";
    case 3: return "Tombol darurat ditekan";
    case 4: return "STM32 kehilangan sinyal dari ESP32";
    case 5: return "Reset tombol di mesin diperlukan (tombol darurat sudah dilepas)";
    default: return "Gangguan konveyor";
  }
}

// loop(): bagikan status terbaru ke task jaringan.
void publishState() {
  portENTER_CRITICAL(&stateMux);
  sharedDev = dev;
  if (stateChanged) heartbeatDue = true;
  portEXIT_CRITICAL(&stateMux);
  stateChanged = false;
}

// Task jaringan: salinan status. due = ada perubahan yang belum terkirim.
DeviceState readState(bool &due) {
  portENTER_CRITICAL(&stateMux);
  const DeviceState copy = sharedDev;
  due = heartbeatDue;
  portEXIT_CRITICAL(&stateMux);
  return copy;
}

// Jumlah laporan pemilahan yang belum tersimpan di Firebase.
unsigned pendingSortEvents() {
  return (unsigned)uxQueueMessagesWaiting(sortQueue) + (hasSending ? 1 : 0);
}

#if DEBUG_INJECT_FROM_USB
// Proses satu baris seolah datang dari STM32, mis. "STS,RUN,0".
void injectFromStm(const char *body) {
  pp_msg_t msg;
  // Pesan internal (STM32 virtual), bukan dari kabel UART: boleh tanpa checksum.
  if (pp_parse_body_ex(body, strlen(body), &msg, true) == PP_MSG) handleStmMessage(msg);
}

void updateVirtualStm() {
  if (!virtualStm || millis() - lastVirtualStsMs < 1000) return;
  lastVirtualStsMs = millis();
  injectFromStm(virtualRunning ? "STS,RUN,0" : "STS,STOP,0");
}
#endif

void sendToStm(const char *type, const char *field = nullptr) {
#if DEBUG_INJECT_FROM_USB
  if (virtualStm) {
    if (strcmp(type, "CMD") == 0 && field) {
      virtualRunning = strcmp(field, "START") == 0;
      char reply[24];
      snprintf(reply, sizeof reply, "ACK,%s", field);
      Serial.printf("[SIM] STM32 virtual menerima %s\n", field);
      injectFromStm(reply);
      lastVirtualStsMs = 0;  // kirim STS berikutnya segera
    }
    return;
  }
#endif
  char frame[PP_MAX_LINE + 8];
  const char *fields[1] = {field};
  const size_t n = pp_build(frame, sizeof frame, type, fields, field ? 1 : 0);
  if (n == 0) return;
  StmSerial.write((const uint8_t *)frame, n);
  if (strcmp(type, "PING") != 0) Serial.printf("[STM] -> %s", frame);
}

// ---------------------------------------------------------------------------
// Laporan pemilahan
// ---------------------------------------------------------------------------
// Dipanggil loop() untuk setiap hasil dari sorter.cpp, juga untuk pesan
// "$SRT,<kategori>,<OK|FAIL>,<item>" dari STM32 atau Serial Monitor, contoh:
//
//   laporkanPemilahan(KATEGORI_LOGAM, true, "Kaleng minuman");
//   laporkanPemilahan(KATEGORI_ANORGANIK, false);   // gagal dipilah
// ---------------------------------------------------------------------------
void laporkanPemilahan(const char *kategori, bool berhasil, const char *item = "") {
  if (!isCategory(kategori)) {
    Serial.printf("[SORT] kategori tidak dikenal: %s\n", kategori);
    return;
  }
  SortEvent e;
  strlcpy(e.category, kategori, sizeof e.category);
  strlcpy(e.item, item ? item : "", sizeof e.item);
  e.ok = berhasil;
  e.timestampMs = epochMs();
  if (uxQueueSpacesAvailable(sortQueue) == 0) {  // penuh: buang yang paling lama
    SortEvent dropped;
    if (xQueueReceive(sortQueue, &dropped, 0) == pdTRUE) {
      Serial.printf("[SORT] antrean penuh, laporan terlama dibuang: %s\n", dropped.item);
    }
  }
  xQueueSend(sortQueue, &e, 0);
  const unsigned waiting = pendingSortEvents();
  Serial.printf("[SORT] %s %s %s (antrean %u)\n", kategori, berhasil ? "OK" : "FAIL",
                e.item, waiting);
}

// ---------------------------------------------------------------------------
// Pesan dari STM32
// ---------------------------------------------------------------------------
// Serahkan hasil perintah yang sedang menunggu ke task jaringan.
void finishPending(bool ok, const char *reason) {
  pending.active = false;
  if (!pending.issuedAt) {
    Serial.printf("[USB] %s %s %s\n", pending.code, ok ? "DONE" : "FAILED", reason);
    return;
  }
  CommandResult r;
  strlcpy(r.code, pending.code, sizeof r.code);
  r.ok = ok;
  strlcpy(r.reason, reason, sizeof r.reason);
  r.issuedAt = pending.issuedAt;
  r.atMs = millis();
  if (xQueueSend(resultQueue, &r, 0) != pdTRUE) {
    Serial.printf("[CMD] antrean hasil penuh, hasil %s tidak dilaporkan\n", r.code);
  }
}

void handleStmMessage(const pp_msg_t &m) {
  if (pp_is(&m, "STS")) {
    const bool running = strcmp(pp_field(&m, 0), "RUN") == 0;
    const char *code = pp_field(&m, 1);
    if (m.nfields != 2 || (!running && strcmp(pp_field(&m, 0), "STOP") != 0) ||
        code[0] < '0' || code[0] > '5' || code[1] || (running && code[0] != '0')) return;
    const uint8_t fault = code[0] - '0';
    const bool changed = !dev.stmOnline || running != dev.conveyorRunning || fault != dev.faultCode;
    if (changed) stateChanged = true;
    if (changed || printNextStatus) {
      printNextStatus = false;
      Serial.printf("[STM] %s gangguan=%u\n", pp_field(&m, 0), fault);
    }
    dev.stmOnline = true;
    dev.lastStmMs = millis();
    dev.conveyorRunning = running;
    dev.faultCode = fault;
    if (fault == 0) dev.systemOn = running;
  } else if (pp_is(&m, "ACK") || pp_is(&m, "NAK")) {
    const bool ack = pp_is(&m, "ACK");
    if (m.nfields != (ack ? 1 : 2) || (!ack && !pp_field(&m, 1)[0])) return;
    const char *cmd = pp_field(&m, 0);
    Serial.printf("[STM] <- %s %s %s\n", m.type, cmd, pp_field(&m, 1));
    if (pending.active && !pending.waitHoming && strcmp(cmd, pending.code) == 0) {
      // STS menentukan gerak sabuk. ACK hanya mengonfirmasi perintah.
      if (ack && strcmp(cmd, "STOP") == 0) dev.systemOn = false;
      stateChanged = true;
      // NAK: teruskan alasan STM32 (ESTOP, LOCAL_RESET, ...) ke aplikasi.
      finishPending(ack, ack ? "" : pp_field(&m, 1));
    }
  } else if (pp_is(&m, "SRT")) {
    laporkanPemilahan(pp_field(&m, 0), strcmp(pp_field(&m, 1), "OK") == 0,
                      pp_field(&m, 2));
  }
}

// Perintah yang diketik di Serial Monitor. true jika sudah ditangani.
bool handleUsbCommand(const pp_msg_t &m) {
  if (pp_is(&m, "PING") && m.nfields == 0) {
    printNextStatus = true;
    sendToStm("PING");
    return true;
  }
  if (pp_is(&m, "CMD")) {
    const char *cmd = pp_field(&m, 0);
    const bool stop = strcmp(cmd, "STOP") == 0;
    if (m.nfields != 1 || (!stop && strcmp(cmd, "START") != 0)) {
      Serial.println("[USB] gunakan $CMD,START atau $CMD,STOP");
      return true;
    }
    if (!stop && (pending.active || uxQueueMessagesWaiting(commandQueue))) {
      Serial.println("[USB] perintah sebelumnya masih diproses");
      return true;
    }
    AppCommand local = {};  // issuedAt=0: balasan hanya ke konsol USB
    strlcpy(local.code, cmd, sizeof local.code);
    if (xQueueSend(commandQueue, &local, 0) != pdTRUE) Serial.println("[USB] antrean penuh");
    return true;
  }
  if (pp_is(&m, "CAL")) {
    Sorter::setCalibration(strcmp(pp_field(&m, 0), "ON") == 0);
    return true;
  }
  if (pp_is(&m, "TES")) {
    Sorter::testPusher((uint8_t)atoi(pp_field(&m, 0)));
    return true;
  }
  if (pp_is(&m, "GES")) {  // geser sedikit untuk meluruskan: $GES,<servo>,<ms>
    const int ms = atoi(pp_field(&m, 1));
    if (ms <= 0 || ms > 2000) {
      Serial.println("[TES] format: $GES,<0..2>,<1..2000 ms>");
    } else {
      Sorter::testPusher((uint8_t)atoi(pp_field(&m, 0)), (uint16_t)ms);
    }
    return true;
  }
#if DEBUG_INJECT_FROM_USB
  if (pp_is(&m, "SIM")) {
    const bool enable = strcmp(pp_field(&m, 0), "ON") == 0;
    if (enable == virtualStm) return true;
    if (pending.active || dev.conveyorRunning || (enable && dev.stmOnline)) {
      Serial.println("[SIM] hentikan konveyor dan lepaskan STM32 sebelum simulasi");
      return true;
    }
    virtualStm = enable;
    virtualRunning = false;
    dev.stmOnline = false;
    stateChanged = true;
    Serial.printf("[SIM] STM32 virtual %s\n", virtualStm ? "AKTIF" : "MATI");
    return true;
  }
  if (virtualStm || pp_is(&m, "SRT")) return false;
#endif
  return true;
}

void readSerialInto(Stream &port, pp_reader_t &reader, const char *source, bool fromUsb) {
  for (int i = 0; i < PP_MAX_LINE + 2 && port.available(); i++) {
    pp_msg_t msg;
    const pp_result_t res = pp_reader_feed(&reader, (char)port.read(), &msg);
    if (res == PP_MSG) {
      if (fromUsb && handleUsbCommand(msg)) continue;
#if DEBUG_INJECT_FROM_USB
      if (!fromUsb && virtualStm) continue;
#endif
      handleStmMessage(msg);
    } else if (res != PP_NONE) {
      Serial.printf("[%s] frame ditolak (kode %d)\n", source, res);
    }
  }
}

// E-stop ditekan (3) atau sudah dilepas tetapi belum di-RESET (5).
bool estopLatched() { return dev.faultCode == 3 || dev.faultCode == 5; }

const char *startBlockedReason() {
  if (!dev.stmOnline) return "STM_OFFLINE";
  if (dev.faultCode == 3) return "ESTOP";
  if (dev.faultCode == 1 || dev.faultCode == 5) return "LOCAL_RESET";
  return nullptr;
}

// Teruskan perintah aplikasi (dari task jaringan) ke STM32.
// START ditahan sampai ketiga pendorong mundur, supaya sabuk tidak berjalan
// dengan pendorong yang tertinggal melintang setelah E-stop. STOP membatalkan
// START yang sedang menunggu, termasuk pemulihan pendorong.
// START juga bisa tiba saat tes manual masih berjalan ($GES maksimal 2000 ms).
constexpr uint32_t kHomingMaxMs = 2000UL + SERVO_ORGANIK_RETURN_MS + SERVO_LOGAM_RETURN_MS +
                                  SERVO_RECYCLABLE_RETURN_MS + 3 * (SERVO_STOP_MS + SERVO_REST_MS)
                                  + 1000;

void forwardAppCommands() {
  AppCommand c;
  while (xQueueReceive(commandQueue, &c, 0) == pdTRUE) {
    const bool stop = strcmp(c.code, "STOP") == 0;
    if (stop) {
      Sorter::cancelHoming();
      if (pending.active && strcmp(pending.code, "START") == 0) finishPending(false, "CANCELLED");
    }
    strlcpy(pending.code, c.code, sizeof pending.code);
    pending.active = true;
    pending.sentMs = millis();
    pending.issuedAt = c.issuedAt;
    pending.waitHoming = !stop && !dev.conveyorRunning;
    if (pending.waitHoming) {
      if (!startBlockedReason()) Sorter::requestHoming();
    } else {
      sendToStm("CMD", c.code);
    }
  }
  if (!pending.active || !pending.waitHoming) return;
  if (const char *reason = startBlockedReason()) {
    Sorter::cancelHoming();
    finishPending(false, reason);
    return;
  }
  if (millis() - pending.sentMs > kHomingMaxMs) {
    Sorter::cancelHoming();
    Serial.println("[CMD] waktu tunggu pendorong kembali ke posisi awal habis");
    finishPending(false, "NO_REPLY");
  } else if (Sorter::homingDone()) {
    pending.waitHoming = false;
    pending.sentMs = millis();
    sendToStm("CMD", pending.code);
  }
}

void checkStmLink() {
  if (dev.stmOnline && millis() - dev.lastStmMs > STM_LINK_TIMEOUT_MS) {
    dev.stmOnline = false;
    dev.conveyorRunning = false;
    Sorter::cancelHoming();
    if (pending.active) finishPending(false, "STM_OFFLINE");
    sendToStm("CMD", "STOP");
    stateChanged = true;
    Serial.println("[STM] link terputus");
  }
  if (pending.active && !pending.waitHoming &&
      millis() - pending.sentMs > COMMAND_ACK_TIMEOUT_MS) {
    Serial.printf("[STM] tidak ada balasan untuk %s\n", pending.code);
    finishPending(false, "NO_REPLY");
  }
  // Tanpa STS, hentikan PING agar watchdog STM32 juga menangani RX satu arah.
  if (dev.stmOnline && millis() - lastPingMs >= STM_PING_INTERVAL_MS) {
    lastPingMs = millis();
    sendToStm("PING");
  }
}

// ---------------------------------------------------------------------------
// Firebase — semua fungsi di bagian ini hanya dipanggil task jaringan
// ---------------------------------------------------------------------------
// Tulis kembali dokumen lengkap hanya jika belum diganti sejak GET.
bool writeCommandStatus(JsonDocument &doc, const String &etag, const char *status,
                        const char *reason = nullptr) {
  doc["status"] = status;
  if (reason && reason[0]) doc["reason"] = reason;
  else doc.remove("reason");
  String body;
  serializeJson(doc, body);
  if (firebase.putIfMatch("commands/latest", body, etag)) return true;
  Serial.printf("[FB] gagal update status perintah: %s\n", firebase.lastError().c_str());
  return false;
}

void sendHeartbeat() {
  // Tandai terkirim sebelum request: perubahan yang terjadi selama request
  // berjalan akan menyalakan heartbeatDue lagi.
  portENTER_CRITICAL(&stateMux);
  const DeviceState state = sharedDev;
  const bool wasDue = heartbeatDue;
  heartbeatDue = false;
  portEXIT_CRITICAL(&stateMux);

  JsonDocument doc;
  doc["system_status"] = state.systemOn ? "ON" : "OFF";
  doc["conveyor_status"] = state.conveyorRunning ? "RUNNING" : "STOPPED";
  doc["connection_status"] = "CONNECTED";
  doc["last_updated"][".sv"] = "timestamp";  // waktu server Firebase
  doc["error"] = faultText(state);
  String body;
  serializeJson(doc, body);
  if (!firebase.patch("system_status", body)) {
    if (wasDue) {
      portENTER_CRITICAL(&stateMux);
      heartbeatDue = true;
      portEXIT_CRITICAL(&stateMux);
    }
    Serial.printf("[FB] heartbeat gagal: %s\n", firebase.lastError().c_str());
  }
  lastHeartbeatMs = millis();
}

void flushSortQueue() {
  lastSortAttemptMs = 0;
  uint8_t sent = 0;
  while (sent < 4) {
    if (!hasSending) {
      if (xQueueReceive(sortQueue, &sending, 0) != pdTRUE) return;
      hasSending = true;
    }
    const SortEvent &e = sending;
    JsonDocument doc;
    doc["category"] = e.category;
    doc["status"] = e.ok ? "SUCCESS" : "FAILED";
    if (e.item[0]) doc["item"] = e.item;
    if (e.timestampMs) {
      doc["timestamp"] = e.timestampMs;
    } else {
      doc["timestamp"][".sv"] = "timestamp";
    }
    String body;
    serializeJson(doc, body);
    if (!firebase.post("sortings", body)) {
      Serial.printf("[FB] kirim pemilahan gagal: %s\n", firebase.lastError().c_str());
      lastSortAttemptMs = millis();  // coba lagi 2 dtk kemudian
      return;
    }
    hasSending = false;
    sent++;
  }
}

void reportBins(bool force) {
  // Salin dulu: loop() terus mengukur selama request berjalan.
  float percent[BinSensors::kCount];
  bool changed = force;
  for (uint8_t i = 0; i < BinSensors::kCount; i++) {
    percent[i] = BinSensors::percent(i);
    if (fabsf(percent[i] - lastReportedPct[i]) >= BIN_REPORT_DELTA_PCT) {
      changed = true;
    }
  }
  if (!changed) return;

  // Multi-path update: satu PATCH untuk keempat tempat sampah.
  JsonDocument doc;
  uint8_t count = 0;
  for (uint8_t i = 0; i < BinSensors::kCount; i++) {
    if (isnan(percent[i])) continue;  // sensor belum terpasang/gagal
    const String k = BinSensors::key(i);
    const float pct = roundf(percent[i] * 10.0f) / 10.0f;
    doc[k + "/id"] = "bin_" + k;
    doc[k + "/category"] = k;
    doc[k + "/capacity_percentage"] = pct;
    doc[k + "/status"] = binStatus(pct);
    doc[k + "/last_updated"][".sv"] = "timestamp";
    count++;
  }
  lastBinReportMs = millis();
  if (count == 0) return;

  String body;
  serializeJson(doc, body);
  if (firebase.patch("bins", body)) {
    for (uint8_t i = 0; i < BinSensors::kCount; i++) {
      if (!isnan(percent[i])) lastReportedPct[i] = percent[i];
    }
  } else {
    Serial.printf("[FB] kirim kapasitas gagal: %s\n", firebase.lastError().c_str());
  }
}

// knownFresh: perintah pasti ditulis setelah polling berhasil sebelumnya, yang
// belum lebih lama dari COMMAND_MAX_AGE_MS. Dipakai selama jam belum sinkron.
void handleCommandJson(const String &body, const String &etag, bool knownFresh) {
  if (body == "null" || body.length() == 0) return;
  JsonDocument doc;
  if (deserializeJson(doc, body)) return;

  const char *status = doc["status"] | "";
  const char *command = doc["command"] | "";
  const uint64_t issuedAt = doc["issued_at"] | (uint64_t)0;
  const bool isPending = strcmp(status, "PENDING") == 0;
  CommandResult result;
  while (xQueuePeek(resultQueue, &result, 0) == pdTRUE) {
    if ((isPending || strcmp(status, "ACK") == 0) && result.issuedAt == issuedAt &&
        strcmp(result.code, command) == 0 && millis() - result.atMs <= COMMAND_RESULT_MAX_AGE_MS) {
      // Jika PUT gagal, GET berikutnya memeriksa ulang identitas sebelum mencoba lagi.
      if (writeCommandStatus(doc, etag, result.ok ? "DONE" : "FAILED", result.reason)) {
        xQueueReceive(resultQueue, &result, 0);
      }
      return;
    }
    xQueueReceive(resultQueue, &result, 0);
  }
  if (!isPending || !issuedAt ||
      (issuedAt == lastHandled.issuedAt && strcmp(command, lastHandled.code) == 0)) return;
  // START lama tetap ditolak jika penulisan EXPIRED gagal sebelum NTP siap.
  strlcpy(lastHandled.code, command, sizeof lastHandled.code);
  lastHandled.issuedAt = issuedAt;

  const uint64_t now = epochMs();
  // Tanpa jam, START yang umurnya tidak diketahui dianggap lama (mis. sisa
  // sebelum alat restart). STOP tetap diteruskan karena selalu aman.
  const bool expired = now != 0 ? now > issuedAt + COMMAND_MAX_AGE_MS
                                : !knownFresh && strcmp(command, "STOP") != 0;
  if (expired) {
    Serial.printf("[CMD] %s diabaikan (kedaluwarsa)\n", command);
    writeCommandStatus(doc, etag, "FAILED", "EXPIRED");
    return;
  }
  if (strcmp(command, "START") != 0 && strcmp(command, "STOP") != 0) {
    writeCommandStatus(doc, etag, "FAILED", "UNKNOWN");
    return;
  }
  Serial.printf("[CMD] %s dari aplikasi\n", command);
  // Teruskan ke STM32 dulu agar START/STOP tidak menunggu request HTTPS.
  // Poll berikutnya mencocokkan balasan STM32 dengan perintah terbaru.
  if (xQueueSend(commandQueue, &lastHandled, 0) != pdTRUE) {
    writeCommandStatus(doc, etag, "FAILED", "NO_REPLY");
    return;
  }
  writeCommandStatus(doc, etag, "ACK");
}

void pollCommand() {
  lastCommandPollMs = millis();
  const uint32_t startMs = lastCommandPollMs;
  String body, etag;
  if (firebase.get("commands/latest", body, &etag)) {
    const bool knownFresh =
        commandPolledOnce && millis() - lastGoodCommandPollMs <= COMMAND_MAX_AGE_MS;
    commandPolledOnce = true;
    lastGoodCommandPollMs = startMs;
    handleCommandJson(body, etag, knownFresh);
  } else {
    Serial.printf("[FB] baca perintah gagal: %s\n", firebase.lastError().c_str());
  }
}

void pollSettings() {
  lastSettingsPollMs = millis();
  String body;
  if (!firebase.get("settings", body) || body == "null") return;
  JsonDocument doc;
  if (deserializeJson(doc, body)) return;
  almostFullThreshold = doc["almost_full_threshold"] | almostFullThreshold;
  fullThreshold = doc["full_threshold"] | fullThreshold;
  settingsLoaded = true;
}

// Diagnosis Wi-Fi: alasan terakhir putus/gagal (diisi dari event Wi-Fi).
volatile uint8_t lastWifiReason = 0;
volatile bool wifiReasonPending = false;

void onWifiDisconnected(WiFiEvent_t, WiFiEventInfo_t info) {
  const uint8_t r = info.wifi_sta_disconnected.reason;
  // 8 dan 36 = ESP32 sendiri yang memutus (saat mencoba ulang), bukan
  // penyebab gagal. Jangan sampai menimpa alasan yang sebenarnya.
  if (r == WIFI_REASON_ASSOC_LEAVE || r == WIFI_REASON_STA_LEAVING) return;
  lastWifiReason = r;
  wifiReasonPending = true;
}

const char *wifiReasonHint(uint8_t r) {
  switch (r) {
    case WIFI_REASON_NO_AP_FOUND:
      return "SSID tidak terlihat: cek nama persis (huruf besar/kecil, spasi) dan pastikan "
             "jaringan memakai pita 2,4 GHz (ESP32 tidak bisa 5 GHz)";
    case WIFI_REASON_AUTH_FAIL:
    case WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT:
    case WIFI_REASON_HANDSHAKE_TIMEOUT:
    case WIFI_REASON_AUTH_EXPIRE:
      if (!WifiSetup::hasOverride() && useCampusWifi) return "periksa akun SSO, batas perangkat dan sertifikat RADIUS";
      return "kata sandi salah, atau keamanan hotspot WPA3-only (ubah ke WPA2-Personal)";
    case WIFI_REASON_ASSOC_TOOMANY:
      return "akses poin penuh";
    case WIFI_REASON_BEACON_TIMEOUT:
      return "sinyal hilang: periksa jangkauan akses poin";
    default:
      return "";
  }
}

// Daftar jaringan yang terlihat ESP32 (hanya 2,4 GHz). Dipanggil saat SSID
// tidak ditemukan, supaya kelihatan apakah hotspot memang terdeteksi.
void printVisibleNetworks() {
  const int n = WiFi.scanNetworks(false, true);
  Serial.printf("[WIFI] jaringan 2,4 GHz yang terlihat: %d\n", n < 0 ? 0 : n);
  for (int i = 0; i < n && i < 12; i++) {
    Serial.printf("       \"%s\"  rssi=%d dBm  ch=%d%s\n", WiFi.SSID(i).c_str(), WiFi.RSSI(i),
                  WiFi.channel(i), WiFi.SSID(i) == (WifiSetup::hasOverride() ? WifiSetup::ssid() : targetSsid) ? "  <- cocok" : "");
  }
  WiFi.scanDelete();
}

void maintainWifi() {
  if (wifiReasonPending) {
    wifiReasonPending = false;
    const uint8_t r = lastWifiReason;
    const char *hint = wifiReasonHint(r);
    Serial.printf("[WIFI] gagal/putus: alasan %u (%s)%s%s\n", r,
                  WiFi.disconnectReasonName((wifi_err_reason_t)r), hint[0] ? " -> " : "", hint);
  }
  if (WiFi.status() == WL_CONNECTED) return;
  // Satu percobaan diberi waktu 15 s (autentikasi PEAP bisa
  // beberapa detik); percobaan ulang hanya dari sini, bukan auto-reconnect core.
  if (millis() - lastWifiAttemptMs < 15000 && lastWifiAttemptMs != 0) return;
  lastWifiAttemptMs = millis();
  WiFi.disconnect();
  if (lastWifiReason == WIFI_REASON_NO_AP_FOUND) printVisibleNetworks();
  if (WifiSetup::hasOverride()) WifiSetup::connect();
  else connectConfiguredWifi();
}

void printStatus() {
  static uint32_t last = 0;
  if (millis() - last < 10000) return;
  last = millis();
  Serial.printf("[INFO] wifi=%s fb=%s stm=%s sistem=%s konveyor=%s antrean=%u\n",
                WiFi.status() == WL_CONNECTED ? "ok" : "putus",
                firebaseReady ? "ok" : "belum", dev.stmOnline ? "ok" : "putus",
                dev.systemOn ? "ON" : "OFF", dev.conveyorRunning ? "RUN" : "STOP",
                pendingSortEvents());
  // Sisa terkecil sejak boot; jika mendekati 0, perbesar stack / kecilkan antrean.
  Serial.printf("       memori     heap_min=%lu  stack_jaringan_min=%u byte\n",
                (unsigned long)ESP.getMinFreeHeap(),
                (unsigned)uxTaskGetStackHighWaterMark(networkTaskHandle));
  for (uint8_t i = 0; i < BinSensors::kCount; i++) {
    const float pct = BinSensors::percent(i);
    if (isnan(pct)) {
      Serial.printf("       %-10s sensor belum terbaca\n", BinSensors::key(i));
    } else {
      Serial.printf("       %-10s jarak=%.1f cm  kapasitas=%.1f%%\n", BinSensors::key(i),
                    BinSensors::lastDistanceCm(i), pct);
    }
  }
  if (!Sorter::sensorsActive()) {
    Serial.println("       pemilah    sensor mati (konveyor berhenti, tunggu START)");
  } else {
    Serial.printf("       pemilah    sharp_ir=%s item_di_sabuk=%u\n",
                  Sorter::distanceSensorOk() ? "ok" : "GAGAL", Sorter::itemsInTransit());
  }
}

#if SORTER_JITTER_LOG
void printSorterTiming() {
  static uint32_t last = 0;
  if (millis() - last < SORTER_JITTER_LOG_MS) return;
  last = millis();
  Sorter::TimingStats t;
  if (!Sorter::takeTimingStats(t)) return;
  Serial.printf("JIT,%llu,%lu,%lu,%lu,%ld,%lu,%lu\n", epochMs(), (unsigned long)millis(),
                (unsigned long)t.ticks, (unsigned long)t.maxPeriodUs, (long)t.maxLateUs,
                (unsigned long)t.maxExecUs, (unsigned long)t.lateOver1ms);
}
#endif

// ---------------------------------------------------------------------------
// Task jaringan
// ---------------------------------------------------------------------------
// Sebagian jaringan memblokir UDP/NTP. Gunakan waktu build hanya untuk
// membuka HTTPS tanpa kredensial. Setelah menerima Date, buat koneksi baru
// ke Firebase sehingga sertifikat diperiksa lagi dengan waktu server.
static bool syncHttpsClock() {
  struct tm build = {};
  if (!strptime(__DATE__ " " __TIME__, "%b %d %Y %H:%M:%S", &build)) return false;
  const time_t floorTime = mktime(&build) - 86400;
  if (!provisionalClock && epochMs()) return true;
  provisionalClock = true;
  struct timeval tv = {floorTime, 0};
  settimeofday(&tv, nullptr);
  WiFiClientSecure tls;
  tls.useBuiltinCACertBundle();
  HTTPClient http;
  http.setReuse(false);
  http.setTimeout(6000);
  http.setConnectTimeout(6000);
  if (!http.begin(tls, "https://www.google.com/generate_204")) return false;
  const char *headers[] = {"Date"};
  http.collectHeaders(headers, 1);
  int code = http.GET();
  String date = http.header("Date");
  http.end();
  struct tm utc = {};
  if (code != 204 || !strptime(date.c_str(), "%a, %d %b %Y %H:%M:%S GMT", &utc)) {
    Serial.printf("[FB] sinkronisasi HTTPS gagal (%d)\\n", code);
    return false;
  }
  tv.tv_sec = mktime(&utc);
  if (tv.tv_sec < floorTime || settimeofday(&tv, nullptr) != 0) return false;
  provisionalClock = false;
  Serial.println("[FB] waktu HTTPS siap");
  return true;
}

void networkTick() {
  maintainWifi();
  if (WiFi.status() != WL_CONNECTED) return;
  // Arduino-ESP32 3.3.12 clears DNS on the first lookup after getting an IP.
  // An outstanding SNTP lookup during this clear can assert in udp_new_ip_type.
  // Prime DNS before SNTP. TLS certificate validation needs the correct time.
  static bool timeStarted = false;
  if (!timeStarted) {
    IPAddress ignored;
    Network.hostByName("pool.ntp.org", ignored);
    configTime(0, 0, "pool.ntp.org", "time.google.com");
    timeStarted = true;
  }
  static uint32_t lastClockTry = 0;
  if (!epochMs()) {
    if (millis() - lastClockTry < 20000) return;
    lastClockTry = millis();
    Serial.println("[FB] menunggu NTP, mencoba waktu HTTPS");
    if (!syncHttpsClock()) return;
  }
  const bool authOk = firebase.ensureAuth();
  firebaseReady = firebase.ready();
  if (!authOk) {
    static uint32_t lastLog = 0;
    if (millis() - lastLog > 10000) {
      lastLog = millis();
      Serial.printf("[FB] %s\n", firebase.lastError().c_str());
    }
    return;
  }

  if (millis() - lastCommandPollMs >= COMMAND_POLL_INTERVAL_MS) pollCommand();

  // Tunggu sebentar setelah boot agar status STM32 sudah diketahui.
  // Setiap jenis penulisan diberi jeda minimal agar tidak membanjiri server
  // ketika gagal (mis. rules menolak).
  const uint32_t now = millis();
  bool due;
  const bool stmKnown = readState(due).stmOnline || now - bootMs > STM_LINK_TIMEOUT_MS;
  const uint32_t sinceHeartbeat = now - lastHeartbeatMs;
  if (stmKnown && ((due && sinceHeartbeat >= 1000) ||
                   sinceHeartbeat >= HEARTBEAT_INTERVAL_MS)) {
    sendHeartbeat();
  }
  if ((!settingsLoaded && now - lastSettingsPollMs >= 5000) ||
      now - lastSettingsPollMs >= SETTINGS_POLL_INTERVAL_MS) {
    pollSettings();
  }
  if (pendingSortEvents() > 0 && now - lastSortAttemptMs >= 2000) flushSortQueue();
  const uint32_t sinceBins = now - lastBinReportMs;
  if (sinceBins >= 1000) reportBins(sinceBins >= BIN_REPORT_INTERVAL_MS);
}

void networkTask(void *) {
  for (;;) {
    networkTick();
    vTaskDelay(pdMS_TO_TICKS(5));
  }
}

// ---------------------------------------------------------------------------
void setup() {
  Serial.begin(115200);
  delay(300);
  Serial.println("\n=== PilahPintar ESP32 ===");
  WifiSetup::begin();

  commandQueue = xQueueCreate(4, sizeof(AppCommand));
  resultQueue = xQueueCreate(4, sizeof(CommandResult));
  sortQueue = xQueueCreate(SORT_QUEUE_SIZE, sizeof(SortEvent));
  if (!commandQueue || !resultQueue || !sortQueue) {
    Serial.println("Memori tidak cukup untuk antrean: kecilkan SORT_QUEUE_SIZE");
    while (true) delay(1000);
  }

  StmSerial.setRxBufferSize(1024);
  StmSerial.begin(STM_UART_BAUD, SERIAL_8N1, STM_UART_RX_PIN, STM_UART_TX_PIN);
  pp_reader_init(&stmReader);  // UART STM32: checksum wajib
  pp_reader_init(&usbReader);
  usbReader.allow_no_checksum = true;  // konsol USB: boleh diketik manual tanpa *CS
  Serial.println("Master STM32: $CMD,START | $CMD,STOP | $PING");
  Serial.println("Perintah: $CAL,ON kalibrasi | $TES,0..2 uji pendorong | $GES,0..2,ms luruskan");
#if DEBUG_INJECT_FROM_USB
  Serial.println("Mode uji: $SIM,ON = STM32 virtual | $SRT,logam,OK,Kaleng = laporan pemilahan");
#endif

  BinSensors::begin();
  Sorter::begin();
  sendToStm("PING");
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(false);  // percobaan ulang diatur maintainWifi()
  WiFi.setSleep(false);          // hotspot HP sering bermasalah dengan modem sleep
  WiFi.onEvent(onWifiDisconnected, ARDUINO_EVENT_WIFI_STA_DISCONNECTED);
  maintainWifi();

  firebase.begin(FIREBASE_API_KEY, FIREBASE_DATABASE_URL, FIREBASE_DEVICE_EMAIL,
                 FIREBASE_DEVICE_PASSWORD);
  bootMs = millis();

  // loop() di atas task jaringan supaya $PING dan pengukuran ultrasonik
  // (pulseIn) tidak terganggu perhitungan TLS.
  vTaskPrioritySet(nullptr, LOOP_TASK_PRIORITY);
  if (xTaskCreatePinnedToCore(networkTask, "network", NETWORK_TASK_STACK, nullptr,
                              NETWORK_TASK_PRIORITY, &networkTaskHandle,
                              NETWORK_TASK_CORE) != pdPASS) {
    Serial.println("Memori tidak cukup untuk task jaringan");
    while (true) delay(1000);
  }
}

// Hanya pekerjaan lokal. Jangan memanggil apa pun yang menunggu jaringan.
void loop() {
  readSerialInto(StmSerial, stmReader, "STM", false);
  readSerialInto(Serial, usbReader, "USB", true);
#if DEBUG_INJECT_FROM_USB
  updateVirtualStm();
#endif
  checkStmLink();
  forwardAppCommands();
  publishState();
  Sorter::setEstop(estopLatched());  // sebelum setConveyorRunning
  Sorter::setConveyorRunning(dev.stmOnline && dev.conveyorRunning);
  Sorter::Report report;
  while (Sorter::popReport(report)) {
    laporkanPemilahan(report.category, report.ok, report.item);
  }
  BinSensors::update();
  printStatus();
#if SORTER_JITTER_LOG
  printSorterTiming();
#endif
  delay(2);  // wajib: beri waktu task jaringan (prioritas lebih rendah)
}
