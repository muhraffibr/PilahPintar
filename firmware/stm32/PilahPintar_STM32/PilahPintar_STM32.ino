/*
 * ============================================================================
 *  PilahPintar — Firmware STM32 (pengendali konveyor)
 * ============================================================================
 *  Board : STM32F411CEU6 "Black Pill"
 *          Arduino IDE -> Board "Generic STM32F4 series",
 *          Board part number "BlackPill F411CE"
 *  Core  : STM32duino (STMicroelectronics) 2.x atau 3.x
 *
 *  Tugas STM32:
 *   - Menjalankan / menghentikan 2 motor konveyor (atas & bawah) sesuai
 *     perintah ESP32, masing-masing dengan soft start.
 *   - Melindungi sistem: tombol darurat, arus berlebih, link ESP32 putus.
 *   - Melaporkan status ke ESP32 tiap 1 detik.
 *
 *  Protokol UART (detail: pp_protocol.h & firmware/README.md):
 *    ESP32 -> STM32 : $CMD,START   $CMD,STOP   $PING
 *    STM32 -> ESP32 : $ACK,<cmd>   $NAK,<cmd>,<alasan>
 *                     $STS,<RUN|STOP>,<kode_gangguan>
 *  Alasan NAK     : ESTOP (tombol darurat masih ditekan), LOCAL_RESET (perlu
 *                   tombol RESET di mesin), UNKNOWN
 *
 *  Kode gangguan: 0 normal · 1 arus berlebih · 2 macet · 3 tombol darurat
 *                 4 link ESP32 putus
 *                 5 tombol darurat sudah dilepas, menunggu RESET lokal
 * ============================================================================
 */
#include "config.h"
#include "pp_protocol.h"

enum : uint8_t {
  FAULT_NONE = 0,
  FAULT_OVERCURRENT = 1,
  FAULT_JAM = 2,
  FAULT_ESTOP = 3,
  FAULT_LINK = 4,
  FAULT_RESET_REQUIRED = 5,  // e-stop dilepas, gangguan masih terkunci
};

// STM32duino 3.x mengganti nama kelas HardwareSerial menjadi Uart.
#if defined(STM32_CORE_VERSION_MAJOR) && (STM32_CORE_VERSION_MAJOR >= 3)
Uart EspSerial(PIN_ESP_RX, PIN_ESP_TX);
#else
HardwareSerial EspSerial(PIN_ESP_RX, PIN_ESP_TX);
#endif
pp_reader_t reader;

// Log debug lewat USB, hanya aktif bila Tools -> USB support = "CDC (generic
// 'Serial' supersede U(S)ART)". Tanpa CDC, makro ini kosong dan jalur UART ke
// ESP32 (EspSerial) tidak terpengaruh.
#if defined(USBCON) && defined(USBD_USE_CDC)
#define USB_LOG 1
#else
#define USB_LOG 0
#endif

struct Motor {
  int pwm;
  int in1;
  int in2;
  int targetDuty;
  int duty;
  uint32_t lastRampMs;
};
Motor motors[] = {
    {PIN_MOTOR_A_PWM, PIN_MOTOR_A_IN1, PIN_MOTOR_A_IN2, MOTOR_A_DUTY, 0, 0},  // konveyor atas
    {PIN_MOTOR_B_PWM, PIN_MOTOR_B_IN1, PIN_MOTOR_B_IN2, MOTOR_B_DUTY, 0, 0},  // konveyor bawah
};

bool running = false;
uint8_t fault = FAULT_NONE;
uint32_t lastRxMs = 0;
uint32_t lastStatusMs = 0;
uint32_t overCurrentSinceMs = 0;
uint32_t estopHighSinceMs = 0;
uint32_t resetLowSinceMs = 0;
bool resetHandled = false;  // satu tekanan = satu reset

// ---------------------------------------------------------------------------
// Kirim ke ESP32
// ---------------------------------------------------------------------------
void sendFrame(const char *type, const char *f0 = nullptr, const char *f1 = nullptr) {
  const char *fields[2] = {f0, f1};
  const uint8_t n = f1 ? 2 : (f0 ? 1 : 0);
  char frame[PP_MAX_LINE + 8];
  const size_t len = pp_build(frame, sizeof frame, type, fields, n);
  if (len > 0) EspSerial.write((const uint8_t *)frame, len);
#if USB_LOG
  if (len > 0) {
    Serial.print("[TX ke ESP32] ");
    Serial.write((const uint8_t *)frame, len);  // frame sudah diakhiri '\n'
  }
#endif
}

void sendStatus() {
  char code[4];
  snprintf(code, sizeof code, "%u", fault);
  sendFrame("STS", running ? "RUN" : "STOP", code);
  lastStatusMs = millis();
}

// ---------------------------------------------------------------------------
// Motor
// ---------------------------------------------------------------------------
void applyDuty(Motor &m, int duty) {
  m.duty = constrain(duty, 0, 255);
  analogWrite(m.pwm, m.duty);
}

void motorsStopNow() {
  for (Motor &m : motors) {
    applyDuty(m, 0);
    if (m.in1 >= 0) digitalWrite(m.in1, LOW);
    if (m.in2 >= 0) digitalWrite(m.in2, LOW);
  }
}

void motorsStartRamp() {
  for (Motor &m : motors) m.lastRampMs = millis();
}

// Soft start: naikkan duty tiap motor bertahap sampai kecepatan kerjanya.
void updateRamp() {
  if (!running) return;
  for (Motor &m : motors) {
    if (m.in1 >= 0) digitalWrite(m.in1, HIGH);
    if (m.in2 >= 0) digitalWrite(m.in2, LOW);
    if (m.duty >= m.targetDuty) continue;
    const uint32_t stepMs = m.targetDuty > 0 ? max(1, MOTOR_RAMP_MS / m.targetDuty) : 1;
    if (millis() - m.lastRampMs < stepMs) continue;
    m.lastRampMs = millis();
    applyDuty(m, m.duty + 1);
  }
}

void stopWithFault(uint8_t code) {
  running = false;
  fault = code;
  motorsStopNow();
  sendStatus();  // laporkan segera, jangan tunggu interval
}

// ---------------------------------------------------------------------------
// Perlindungan
// ---------------------------------------------------------------------------
// Aktif jika PB12 HIGH (tombol ditekan / kabel putus) selama ESTOP_DEBOUNCE_MS.
bool estopActive() {
#if USE_ESTOP
  if (digitalRead(PIN_ESTOP) == LOW) {
    estopHighSinceMs = 0;
    return false;
  }
  if (estopHighSinceMs == 0) estopHighSinceMs = millis() | 1;
  return millis() - estopHighSinceMs >= ESTOP_DEBOUNCE_MS;
#else
  return false;
#endif
}

bool overCurrent() {
#if USE_CURRENT_SENSE
  if (analogRead(PIN_CURRENT) < CURRENT_LIMIT_RAW) {
    overCurrentSinceMs = 0;
    return false;
  }
  if (overCurrentSinceMs == 0) overCurrentSinceMs = millis();
  return millis() - overCurrentSinceMs >= CURRENT_TRIP_MS;
#else
  return false;
#endif
}

// Gangguan yang hanya boleh dihapus dengan tombol RESET di mesin.
bool faultLatched() {
#if REQUIRE_LOCAL_RESET
  return fault == FAULT_ESTOP || fault == FAULT_OVERCURRENT ||
         fault == FAULT_RESET_REQUIRED;
#else
  return false;
#endif
}

// true sekali untuk setiap tekanan tombol RESET yang stabil
// LOCAL_RESET_HOLD_MS (debounce).
bool localResetPressed() {
#if REQUIRE_LOCAL_RESET
  if (digitalRead(PIN_LOCAL_RESET) == HIGH) {
    resetLowSinceMs = 0;
    resetHandled = false;
    return false;
  }
  if (resetLowSinceMs == 0) resetLowSinceMs = millis() | 1;
  if (resetHandled || millis() - resetLowSinceMs < LOCAL_RESET_HOLD_MS) return false;
  resetHandled = true;
  return true;
#else
  return false;
#endif
}

void checkSafety() {
  // Tombol darurat dilaporkan juga saat konveyor diam, supaya aplikasi tahu.
  if (estopActive()) {
    if (running || fault != FAULT_ESTOP) stopWithFault(FAULT_ESTOP);
    return;
  }
#if REQUIRE_LOCAL_RESET
  // Tombol darurat sudah dilepas, tetapi gangguan tetap terkunci sampai
  // tombol RESET lokal ditekan.
  if (fault == FAULT_ESTOP) stopWithFault(FAULT_RESET_REQUIRED);
  if (localResetPressed() && faultLatched()) {
    fault = FAULT_NONE;  // hanya menghapus gangguan, konveyor tetap diam
    sendStatus();
  }
#endif
  if (!running) return;
  if (overCurrent()) {
    stopWithFault(FAULT_OVERCURRENT);
  } else if (LINK_TIMEOUT_MS > 0 && millis() - lastRxMs > LINK_TIMEOUT_MS) {
    stopWithFault(FAULT_LINK);
  }
  // Tambahkan deteksi macet (FAULT_JAM) di sini bila memakai encoder/limit switch.
}

// ---------------------------------------------------------------------------
// Pesan dari ESP32
// ---------------------------------------------------------------------------
void handleMessage(const pp_msg_t &m) {
  lastRxMs = millis();
#if USB_LOG
  Serial.print("[RX dari ESP32] $");
  Serial.print(m.type);
  for (uint8_t i = 0; i < m.nfields; i++) {
    Serial.print(',');
    Serial.print(pp_field(&m, i));
  }
  Serial.println();
#endif
  if (pp_is(&m, "PING")) return;

  if (pp_is(&m, "CMD")) {
    const char *cmd = pp_field(&m, 0);
    if (strcmp(cmd, "START") == 0) {
      if (estopActive()) {
        fault = FAULT_ESTOP;
        sendFrame("NAK", "START", "ESTOP");
      } else if (faultLatched()) {
        // Tombol darurat / arus berlebih: START dari jauh ditolak sampai
        // tombol RESET di mesin ditekan.
        sendFrame("NAK", "START", "LOCAL_RESET");
      } else {
        // Gangguan yang tidak dikunci (mis. link putus) direset oleh START.
        fault = FAULT_NONE;
        running = true;
        motorsStartRamp();
        sendFrame("ACK", "START");
      }
    } else if (strcmp(cmd, "STOP") == 0) {
      running = false;
      motorsStopNow();
      sendFrame("ACK", "STOP");
    } else {
      sendFrame("NAK", cmd, "UNKNOWN");
    }
    sendStatus();
  }
}

void readEsp() {
  while (EspSerial.available()) {
    pp_msg_t msg;
    if (pp_reader_feed(&reader, (char)EspSerial.read(), &msg) == PP_MSG) {
      handleMessage(msg);
    }
  }
}

// LED: menyala = berjalan, kedip cepat = gangguan, kedip lambat = siaga.
void updateLed() {
  bool on;
  if (running) {
    on = true;
  } else if (fault != FAULT_NONE) {
    on = (millis() / 150) % 2;
  } else {
    on = (millis() / 1000) % 2;
  }
  digitalWrite(PIN_LED, on ? LOW : HIGH);  // aktif LOW
}

// ---------------------------------------------------------------------------
void setup() {
  pinMode(PIN_LED, OUTPUT);
  for (Motor &m : motors) {
    pinMode(m.pwm, OUTPUT);
    if (m.in1 >= 0) pinMode(m.in1, OUTPUT);
    if (m.in2 >= 0) pinMode(m.in2, OUTPUT);
  }
#if USE_ESTOP
  pinMode(PIN_ESTOP, INPUT_PULLUP);
#endif
#if REQUIRE_LOCAL_RESET
  pinMode(PIN_LOCAL_RESET, INPUT_PULLUP);
#endif
#if USE_CURRENT_SENSE
  analogReadResolution(12);
#endif
  analogWriteResolution(8);
  analogWriteFrequency(MOTOR_PWM_FREQ_HZ);
  motorsStopNow();

  EspSerial.begin(ESP_BAUD);
  pp_reader_init(&reader);
  lastRxMs = millis();
#if USB_LOG
  Serial.begin(115200);
  Serial.println("[STM32] PilahPintar siap. Status $STS dikirim ke ESP32 tiap 1 s.");
  Serial.println("[STM32] Kode gangguan: 0 normal, 1 arus, 2 macet, 3 e-stop, 4 link, 5 tunggu RESET");
#endif
}

void loop() {
  readEsp();
  checkSafety();
  updateRamp();
  if (millis() - lastStatusMs >= STATUS_INTERVAL_MS) sendStatus();
  updateLed();
}
