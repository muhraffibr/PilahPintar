/*
 * Konfigurasi firmware ESP32 PilahPintar.
 * Board: ESP32 klasik (ESP32-DevKitC V4, modul WROOM-32U).
 * Sesuaikan pin, ukuran tempat sampah, dan geometri konveyor dengan alat Anda.
 *
 * Batasan pin ESP32 klasik:
 *   - GPIO 6–11 dipakai flash: JANGAN dipakai.
 *   - GPIO 34, 35, 36, 39 hanya input dan TIDAK punya pull-up internal.
 *   - GPIO 0, 2, 5, 12, 15 dibiarkan kosong.
 *   - ADC2 tidak bisa dibaca saat Wi-Fi aktif, jadi sensor analog memakai ADC1 (GPIO 32–39).
 */
#pragma once

// uint64 untuk timestamp milidetik di ArduinoJson (harus sebelum include ArduinoJson).
#define ARDUINOJSON_USE_LONG_LONG 1

#if __has_include("secrets.h")
#include "secrets.h"
#else
#warning "secrets.h belum ada: salin secrets.example.h menjadi secrets.h lalu isi Wi-Fi & Firebase."
#include "secrets.example.h"
#endif

// ---------------------------------------------------------------------------
// UART2 ke STM32 (silang: TX ESP32 -> RX STM32, RX ESP32 <- TX STM32, GND bersama)
// ---------------------------------------------------------------------------
#define STM_UART_RX_PIN 25  // ke PA2 (TX) STM32
#define STM_UART_TX_PIN 17  // ke PA3 (RX) STM32
#define STM_UART_BAUD 115200

// ---------------------------------------------------------------------------
// Sensor ultrasonik HY-SRF05 / HC-SR04 — satu per tempat sampah, VCC 5 V.
// PENTING: pin ECHO bertegangan 5 V. Pakai pembagi tegangan
// (ECHO -> 1 kΩ -> pin ESP32 -> 2 kΩ -> GND).
// ---------------------------------------------------------------------------
#define BIN_ORGANIK_TRIG 14
#define BIN_ORGANIK_ECHO 36
#define BIN_RECYCLABLE_TRIG 13
#define BIN_RECYCLABLE_ECHO 39
#define BIN_LOGAM_TRIG 18
#define BIN_LOGAM_ECHO 19
#define BIN_ANORGANIK_TRIG 4
#define BIN_ANORGANIK_ECHO 22

// Jarak sensor ke DASAR tempat sampah saat kosong, dan ke GARIS PENUH (cm).
// Kapasitas = (kosong - jarak) / (kosong - penuh) x 100%.
#define BIN_EMPTY_DISTANCE_CM 46.0f
#define BIN_FULL_DISTANCE_CM 13.0f
// Jarak di bawah ini dibuang: HC-SR04 tidak andal di bawah ±2 cm, dan ECHO yang
// lepas/berderau terbaca 0,0–0,1 cm (dulu dianggap penuh 100%).
// Harus lebih kecil dari BIN_FULL_DISTANCE_CM.
#define BIN_MIN_VALID_CM 2.0f
static_assert(BIN_EMPTY_DISTANCE_CM > BIN_FULL_DISTANCE_CM && BIN_FULL_DISTANCE_CM >= BIN_MIN_VALID_CM,
              "Periksa kalibrasi jarak sensor");
// Jika hanya 2 dari 3 sampel yang sah, selisihnya maksimal sekian (cm).
#define BIN_PAIR_TOLERANCE_CM 3.0f

// ---------------------------------------------------------------------------
// Zona deteksi di konveyor bawah (cara kalibrasi: firmware/README.md bagian 6)
// ---------------------------------------------------------------------------
// Sharp IR GP2Y0A21YK0F (VCC 5 V, output analog 0,4–3,1 V aman untuk ADC).
// Pemasangan diatur SHARP_SIDE_MOUNT di bawah. Pasang kapasitor 10 µF
// di dekat VCC–GND sensor (arus LED-nya berdenyut dan membuat output berisik).
#define SHARP_PIN 32  // ADC1

// LDR + laser pointer (deteksi KERTAS di stasiun recyclable): laser dan LDR
// berdampingan di dinding sisi sensor, setinggi ±15 mm (di bawah sinar Sharp IR),
// sedikit sebelum servo recyclable. Kertas putih memantulkan laser kuat ke LDR.
// AO 3V3, ADC 12 bit. Cek arah dan ambang saat $CAL,ON.
#define USE_LDR 1
#define LDR_PIN 35
#define LDR_BRIGHT_RAW 2000
#define LDR_BRIGHT_BELOW 1

// Hanya input EN driver aktif HIGH. Jangan mencatu laser dari GPIO.
#define LASER_PIN 16
#define USE_LASER 0  // aktifkan setelah driver dan pelindung berkas diverifikasi

// PNP NO dengan konverter level 3,3 V non-inverting, LOW saat idle.
#define USE_INDUCTIVE 1
#define INDUCTIVE_PIN 21
#define INDUCTIVE_ACTIVE_LEVEL HIGH
// Capacitive soil moisture, VCC 3V3. Makin basah, nilai ADC makin KECIL.
#define SOIL_PIN 34  // ADC1

// Sinyal servo crank slider. Daya servo dari LM2596 (5 V tetap aktif saat E-stop), GND disatukan.
#define SERVO_ORGANIK_PIN 27
#define SERVO_LOGAM_PIN 26
#define SERVO_RECYCLABLE_PIN 23

// --- Geometri konveyor bawah (ukur dengan penggaris & stopwatch) ---
// Kecepatan sabuk (mm/detik): tandai sabuk, ukur jarak tempuhnya dalam 10 detik.
// Ukur ulang setiap kali MOTOR_B_DUTY di firmware STM32 diubah.
#define BELT_SPEED_MM_S 100.0f
// Jarak dari titik tengah zona sensor ke titik tengah tiap pendorong (mm).
// Urutan sepanjang sabuk: logam, organik, recyclable, lalu ujung sabuk.
#define PUSHER_LOGAM_DISTANCE_MM 150
#define PUSHER_ORGANIK_DISTANCE_MM 300
#define PUSHER_RECYCLABLE_DISTANCE_MM 450
// Jarak ke ujung sabuk: sampah anorganik tidak didorong, jatuh di sini.
#define BELT_END_DISTANCE_MM 600

// --- Mode pemilahan ---
// 1 = SATU SENSOR, SATU SERVO. Setiap sensor dipasang tepat sebelum servonya;
//     begitu sensor itu mendeteksi sampah, servonya mendorong:
//       stasiun 1  induktif                    -> servo logam       (GPIO 26)
//       stasiun 2  soil -> servo organik     (GPIO 27)
//       stasiun 3  Sharp IR (botol) / LDR terang (kertas) -> servo recyclable (GPIO 23)
//       stasiun 4  ujung sabuk, tanpa sensor: anorganik & sampah lain yang
//                  tidak terdeteksi stasiun 1–3
//     Benda rendah yang lewat Sharp IR tanpa didorong dicatat anorganik dan
//     jatuh di ujung sabuk. Urutan stasiun di sabuk harus seperti di atas:
//     logam paling depan, supaya kaleng sudah terdorong sebelum sampai ke
//     sensor kelembapan di stasiun organik (kaleng bisa basah).
// 0 = semua sensor di satu zona, kategori ditentukan aturan sort_rules.c,
//     servo dijadwalkan dengan PUSHER_*_DISTANCE_MM.
#define SORT_MODE_PER_SENSOR 1
// Jarak dari sensor stasiun ke tengah servonya (mm), searah gerak sabuk.
// 0 = sensor tepat di depan pendorong (servo langsung bergerak saat terdeteksi).
// Pendorong baru maju penuh setelah SERVO_*_PUSH_MS sejak servo mulai,
// jadi kalibrasi nilai ini di alat sampai dorongan mengenai tengah sampah.
#define STATION_ORGANIK_SENSOR_TO_PUSHER_MM 40
#define STATION_LOGAM_SENSOR_TO_PUSHER_MM 40
#define STATION_RECYCLABLE_SENSOR_TO_PUSHER_MM 40
// Tiap kanal harus aktif terus selama ini, baik mode stasiun maupun zona.
#define STATION_MIN_ACTIVE_MS 20
// 1 = LDR + laser terang (kertas) ikut memicu servo recyclable. Butuh USE_LDR 1.
#define STATION_RECYCLABLE_USE_LDR 1

// --- Sharp IR ---
// 1 = DIPASANG DI SAMPING (dinding sisi sensor), menghadap menyeberangi sabuk,
//     setinggi BOTTLE_MIN_HEIGHT_MM (±45 mm) di atas sabuk dan MUNDUR ±10 cm
//     dari permukaan dalam dinding (di dalam kotak berlubang), karena
//     GP2Y0A21 tidak akurat di bawah 10 cm. Hanya benda yang lebih tinggi dari
//     posisi sensor yang memotong sinarnya -> dianggap botol (recyclable).
//     Benda rendah lewat di bawah sinar: tidak terdeteksi, tidak tercatat.
// 0 = dipasang di atas sabuk menghadap ke bawah dan mengukur tinggi benda.
#define SHARP_SIDE_MOUNT 1
// Mode samping: jarak terbaca saat tidak ada benda (ke dinding seberang), mm.
// Isi dengan nilai "sharp=" saat $CAL,ON dan sabuk kosong. Harus <= 800 mm;
// jika dinding seberang lebih jauh, pasang pelat pemantul di seberang sensor.
#define SHARP_SIDE_EMPTY_DISTANCE_MM 300
// Mode samping: sinar dianggap terpotong jika jarak lebih pendek dari
// SHARP_SIDE_EMPTY_DISTANCE_MM dikurangi nilai ini (mm), untuk meredam derau.
#define SHARP_SIDE_TRIGGER_MM 40
// Mode atas: jarak sensor ke permukaan sabuk kosong (mm). Baca nilai "sharp=" saat $CAL,ON.
// GP2Y0A21 hanya akurat 100–800 mm: benda tertinggi harus tetap >= 100 mm dari sensor.
#define SHARP_BELT_DISTANCE_MM 200
// Benda dianggap ada jika lebih tinggi dari ini di atas sabuk (mm). Sharp IR
// lebih berisik daripada sensor ToF, jadi batasnya lebih besar.
#define SHARP_MIN_HEIGHT_MM 15
// Konversi tegangan -> jarak: jarak_cm = A * V^-B (kurva datasheet GP2Y0A21).
// Bisa disesuaikan dari pengukuran dengan penggaris saat $CAL,ON.
#define SHARP_CURVE_A 27.86f
#define SHARP_CURVE_B 1.15f

// --- Deteksi satu item ---
// Item selesai lewat jika semua sensor tidak aktif selama ini (ms).
// Jarak antar sampah di sabuk harus lebih panjang dari zona sensor + jarak ini.
#define ITEM_GAP_MS 150
// Sensor yang aktif terus lebih lama dari ini dianggap tersangkut dan diabaikan
// sampai normal kembali.
#define ITEM_MAX_MS 5000
// Item dianggap gagal jika jadwal dorongnya sudah lewat lebih dari ini (ms).
#define PUSH_LATE_TOLERANCE_MS 150

// --- Aturan klasifikasi (sort_rules.h). WAJIB dikalibrasi dengan $CAL,ON ---
// Soil moisture <= nilai ini dianggap basah (organik).
#define SOIL_WET_RAW 2200
// Benda setinggi ini atau lebih dianggap botol (recyclable).
#define BOTTLE_MIN_HEIGHT_MM 45
// Aturan berbasis LDR + laser (nyalakan setelah ambang ADC LDR dikalibrasi):
// 1 = benda tinggi yang memantulkan laser kuat dianggap styrofoam (anorganik).
#define STYROFOAM_BY_LDR 0
// 1 = benda pendek (<= PAPER_MAX_HEIGHT_MM) yang memantulkan laser kuat dianggap kertas.
#define PAPER_BY_LDR 0
#define PAPER_MAX_HEIGHT_MM 25

// --- Servo crank slider: MG996R versi 360° (continuous rotation) ---
// Mulai dari posisi 0°. RUN_US untuk maju, pulsa kebalikannya untuk mundur
// (2000 -> 1000 us). Tanpa sensor posisi, 180° diperkirakan dari waktu.
// Kalibrasi PUSH_MS (0° -> 180°) dan RETURN_MS (180° -> 0°) secara terpisah
// untuk tiap servo. Saat boot semua pendorong diasumsikan di posisi awal.
#define SERVO_NEUTRAL_US 1500
#define SERVO_ORGANIK_RUN_US 2000
#define SERVO_LOGAM_RUN_US 2000
#define SERVO_RECYCLABLE_RUN_US 2000
#define SERVO_ORGANIK_PUSH_MS 500
#define SERVO_ORGANIK_RETURN_MS 500
#define SERVO_LOGAM_PUSH_MS 500
#define SERVO_LOGAM_RETURN_MS 500
#define SERVO_RECYCLABLE_PUSH_MS 500
#define SERVO_RECYCLABLE_RETURN_MS 500
#define SERVO_REVERSE_PAUSE_MS 100  // netral sebelum berbalik arah
#define SERVO_STOP_MS 60            // netral sebelum melepas PWM
#define SERVO_MIN_US 500     // batas lebar pulsa
#define SERVO_MAX_US 2500

// Satu servo aktif. Setelah PWM dilepas, tunggu sebelum gerakan berikutnya.
// Jeda ini juga berlaku saat tes manual dan pemulihan setelah E-stop.
#define SERVO_REST_MS 120
// Pemetaan sensor -> pendorong (lihat sort_rules.c):
//   induktif -> logam | soil moisture basah -> organik |
//   Sharp IR benda tinggi -> recyclable | tidak ada yang cocok -> anorganik (ujung sabuk)


// ---------------------------------------------------------------------------
// Task FreeRTOS
//   Wi-Fi dan lwIP Arduino-ESP32 berjalan di core 0. Di core 1:
//     sorter   prioritas 20  pemilah, tick 5 ms. Di atas loop() dan task
//                            "arduino_events" (prioritas 19), sehingga jaringan
//                            tidak bisa menunda tick.
//     loop()   prioritas 2   UART + $PING ke STM32, Serial Monitor, ultrasonik
//     network  prioritas 1   Wi-Fi dan HTTPS ke Firebase
//   Request HTTPS bisa memblok puluhan detik saat jaringan buruk. Karena ada di
//   task sendiri, $PING tetap terkirim dan STM32 tidak menghentikan konveyor
//   (gangguan 4 setelah 5 detik tanpa pesan).
//   Jangan pindahkan network ke core 0: watchdog di sana me-restart ESP32 jika
//   core 0 sibuk 5 detik.
// SORTER_JITTER_LOG 1 = cetak baris CSV "JIT" tiap SORTER_JITTER_LOG_MS berisi
//   periode terburuk, keterlambatan terburuk, dan waktu eksekusi tick terburuk.
// ---------------------------------------------------------------------------
#define SORTER_TASK_CORE 1
#define SORTER_TASK_PRIORITY 20
#define LOOP_TASK_PRIORITY 2
#define NETWORK_TASK_CORE 1
#define NETWORK_TASK_PRIORITY 1     // harus < LOOP_TASK_PRIORITY
#define NETWORK_TASK_STACK 10240    // byte; cek stack_jaringan_min di baris status
#define SORTER_JITTER_LOG 1
#define SORTER_JITTER_LOG_MS 10000

// ---------------------------------------------------------------------------
// Interval (ms)
// ---------------------------------------------------------------------------
#define HEARTBEAT_INTERVAL_MS 5000      // system_status.last_updated (app: offline jika > 15 dtk)
#define COMMAND_POLL_INTERVAL_MS 1000   // cek commands/latest
#define BIN_PING_INTERVAL_MS 60         // jeda minimal antarpulsa HC-SR04 (ms)
#define BIN_MEASURE_INTERVAL_MS 250     // 4 sensor bergantian, 1 detik per putaran
#define BIN_REPORT_INTERVAL_MS 10000    // kirim kapasitas minimal tiap 10 dtk
#define BIN_REPORT_DELTA_PCT 1.0f       // atau segera jika berubah >= 1%
#define BIN_JUMP_PCT 5.0f               // perubahan >= ini langsung dipakai tanpa perataan
#define SETTINGS_POLL_INTERVAL_MS 60000 // baca threshold dari aplikasi
#define STM_PING_INTERVAL_MS 1000       // ESP32 -> STM32 "$PING"
#define STM_LINK_TIMEOUT_MS 3000        // STM32 dianggap putus jika tidak ada pesan
#define COMMAND_ACK_TIMEOUT_MS 3000     // tunggu $ACK dari STM32
#define COMMAND_MAX_AGE_MS 30000        // abaikan perintah aplikasi yang lebih tua
#define COMMAND_RESULT_MAX_AGE_MS 15000 // hasil perintah lebih tua tidak ditulis (app menunggu 15 dtk)

// Batas waktu HTTPS, supaya satu request macet tidak lama menahan request lain
// (head-of-line blocking) saat sinyal lemah. Satu request dengan koneksi baru
// paling lama kira-kira DNS + sambung + handshake + respons.
// - Sambung TCP dan tiap tunggu data respons: 3 s. Uji jaringan 21 Nov:
//   99,5% request di koneksi yang dipakai ulang selesai < 3 s.
// - Handshake TLS: 10 s (bawaan core 120 s). Sengaja tidak 3 s: handshake baru
//   median 2,8 s, dan 15 dari 33 melewati 3 s, sehingga ESP32 bisa gagal
//   tersambung ulang terus di sinyal lemah.
#define HTTP_CONNECT_TIMEOUT_MS 3000
#define TLS_HANDSHAKE_TIMEOUT_S 10      // satuan DETIK
#define HTTP_RESPONSE_TIMEOUT_MS 3000

// Laporan pemilahan yang disimpan di RAM selama jaringan putus (48 byte per
// laporan). 256 = ±21 menit pada 1 item per 5 detik. Hilang jika ESP32 restart.
#define SORT_QUEUE_SIZE 256

// 1 = izinkan simulasi STM32 ($SIM,ON) dan laporan uji ($SRT) lewat USB.
#define DEBUG_INJECT_FROM_USB 0
