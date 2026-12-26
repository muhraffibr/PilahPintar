# Integrasi ESP32 + STM32 dengan Aplikasi PilahPintar

Panduan ini menjelaskan cara menyambungkan ESP32 dan STM32 ke aplikasi,
serta cara data di-*parsing* di setiap tahap.

```
 Aplikasi (HP) ◄──── internet ────► Firebase Realtime Database ◄──── Wi-Fi/HTTPS ────► ESP32 (DevKitC V4)
                                                                                        │  UART 115200
                                                                                        ▼
                                                                                 STM32 Black Pill ──► L298N ──► 2 motor konveyor
```

| Perangkat | Tugas | Firmware |
|---|---|---|
| **ESP32-DevKitC V4 (WROOM-32U)** | Pemilah: Sharp IR, LDR + laser, satu induktif LJ12A3-4-Z/BY, soil moisture, 3 servo pendorong (bergiliran). Gateway IoT: ultrasonik 4 tempat sampah, laporan pemilahan, heartbeat, meneruskan START/STOP dari aplikasi | [`esp32/PilahPintar_ESP32`](esp32/PilahPintar_ESP32) |
| **STM32F411CEU6** | 2 motor konveyor (soft start), perlindungan (tombol darurat, arus berlebih, link putus) | [`stm32/PilahPintar_STM32`](stm32/PilahPintar_STM32) |

Kendali dan telemetri lewat Firebase. HP dan ESP32 boleh memakai jaringan
berbeda. Bluetooth hanya digunakan untuk pengaturan Wi-Fi dari dekat.

---

## 1. Siapkan Firebase (sekali saja)

1. Buat Realtime Database dalam mode terkunci. Daftarkan aplikasi Android
   `id.sch.sman1bandung.trash_monitor` di **Project settings → General**.
2. Ikuti [panduan akses dan migrasi](../firebase/SECURITY.md) untuk aturan,
   akun operator, serta akun ESP32. Jangan memakai akun yang sama.
3. Salin `firebase_config.example.json` menjadi `firebase_config.json`.
   Isi Web API Key, App ID, Project ID, Project number (sender ID), dan URL
   database HTTPS sesuai proyek. Jangan masukkan sandi ke aplikasi.
4. Jalankan `.\tools\build_apk.ps1 -Firebase` dari direktori utama.
   Pasang APK dari `output/` lalu masuk memakai akun operator.

---

## 2. Rangkaian

Semua pin bisa diubah di `config.h` masing-masing board. Batasan ESP32 klasik:
GPIO 6–11 dipakai flash, GPIO 34/35/36/39 hanya input tanpa pull-up internal,
GPIO 0/2/5/12/15 dibiarkan kosong. Sensor analog harus di
ADC1 (GPIO 32–39) karena ADC2 tidak bisa dibaca saat Wi-Fi aktif.

### Daya dan tombol darurat

```
Adaptor 24 V 6 A → sekering ┬─ NC1 / kontaktor DC → VS L298N → motor M1 dan M2
                            ├─ induktif LJ12A3-4-Z/BY sesuai label
                            └─ LM2596 → 5 V ┬─ tiga servo (tetap berdaya)
                                            ├─ ESP32, STM32, logika L298N
                                            └─ Sharp IR dan empat HC-SR04
3V3 ESP32 → soil moisture dan LDR
E-stop kontak NC2: PB8 STM32 ↔ GND
Tombol RESET (push button NO): PA0 STM32 ↔ GND (paralel dengan tombol KEY Black Pill)
Semua GND disatukan.
```

- Tombol E-stop jenis jamur **latching** (putar untuk melepas) dengan **dua
  kontak NC**. NC1 hanya memutus +24 V ke VS motor konveyor. Gunakan kontak
  atau kontaktor DC sesuai beban. NC2 terpisah memberi tahu STM32 lewat PB8.
  Uji tanpa motor dan servo. Saat E-stop ditekan, VS harus turun ke 0 V setelah
  kapasitor kosong. Rel 5 V harus tetap aktif. VS kembali saat tombol dilepas.
- Pastikan modul L298N mendukung 24 V dan arus motor. Lepas jumper 5V-EN
  sebelum memberi 5 V eksternal ke logika. Lepas jumper ENA dan ENB untuk PWM.
- **Reset lokal** (`REQUIRE_LOCAL_RESET 1`, bawaan): setelah tombol darurat
  dilepas atau arus berlebih, START dari aplikasi ditolak
  (`$NAK,START,LOCAL_RESET`, aplikasi menampilkan "Reset tombol di mesin
  diperlukan") sampai tombol **RESET** di mesin ditekan. RESET hanya menghapus
  gangguan; konveyor tetap diam sampai START dari aplikasi. Pasang push button
  NO (warna biru/hitam, bukan merah) di panel mesin antara **PA0** dan **GND**.
  Untuk uji di meja cukup tekan tombol **KEY** bawaan Black Pill (juga PA0).
- **Pendorong setelah E-stop** tetap mendapat 5 V. Saat kabar diterima dari STM32,
  ESP32 melepas PWM, membatalkan antrean dan menolak `$TES` serta `$GES` sampai
  RESET. Jika pendorong belum kembali, tes tetap ditolak hingga pemulihan.
  START berikutnya menarik pendorong mundur sebelum sabuk jalan.
  Firmware menghitung waktu hingga PWM dilepas tanpa umpan balik posisi.
  Gangguan komunikasi dapat menunda atau mencegah pelepasan PWM.
  **Isolasi semua sumber daya dan pastikan mekanisme aman sebelum disentuh.**
  E-stop ini tidak menjamin servo berhenti. Periksa posisi sebelum START,
  terutama setelah ESP32 mati karena catatan sisa gerakan hilang.
- Setel LM2596 ke 5,0 V dengan multimeter sebelum memasang beban.
- Ukur arus puncak pada jalur 5 V saat satu servo bekerja dengan beban.
  Dua servo lain tetap mendapat daya walau PWM dilepas. Pastikan tegangan
  stabil bersama beban elektronik lainnya.
- Skema motor hanya menggambarkan jalur sinyal. Pastikan catu VS, VSS,
  GND bersama dan jalur SENSE L298N terpasang sesuai modul.
  **Lepas kabel E-stop lama dari PB12 sebelum menyalakan alat.** PB12 kini
  keluaran IN1. Kontak NC2 ke PB8 adalah tambahan di luar gambar.

### ESP32 ↔ STM32 (UART)

ESP32 bertindak sebagai **master**, STM32 sebagai **slave**. ESP32 menerima
perintah dari aplikasi atau USB, membaca sensor, dan mengatur pendorong.
STM32 menjalankan kedua motor dan memeriksa kondisi lokal sebelum START.

| ESP32 | STM32 Black Pill | Keterangan |
|---|---|---|
| GPIO **17** (TX2) | **PA3** (RX USART2) | data ESP32 → STM32 |
| GPIO **25** (RX2) | **PA2** (TX USART2) | data STM32 → ESP32 |
| **GND** | **GND** | wajib, tanpa ini data rusak |

Kedua board memakai logika 3,3 V, jadi bisa disambung langsung tanpa
level shifter. Kabel TX selalu disilang ke RX.

### Sensor pemilah dan servo (di ESP32)

| Komponen | Pin ESP32 | Catatan |
|---|---|---|
| Sharp IR GP2Y0A21YK0F | **32**, VCC **5V** | `SHARP_SIDE_MOUNT 1`: di dinding sisi sensor, setinggi ±45 mm di atas sabuk, **mundur ±10 cm** dari permukaan dalam dinding (dalam kotak berlubang), menghadap menyeberangi sabuk. Kapasitor 10 µF di VCC–GND sensor |
| LDR AO | **35**, VCC **3V3** | Pantulan kertas, ADC1 |
| Soil moisture kapasitif AO | **34**, VCC **3V3** | Kelembapan, ADC1 |
| Induktif PNP NO | **21** | Keluaran konverter level 3,3 V aktif HIGH |
| Driver laser EN | **16** | Aktif HIGH, bawaan mati (`USE_LASER 0`) |
| Servo 1 logam | **26** | 5 V dari buck, `$TES,1` |
| Servo 2 organik | **27** | 5 V dari buck, `$TES,0` |
| Servo 3 recyclable | **23** | 5 V dari buck, `$TES,2` |

**Jangan pasang keluaran PNP 24 V atau ECHO 5 V langsung ke GPIO.**
Satu resistor seri pada gambar tidak cukup. Gunakan antarmuka PNP 24 V ke
3,3 V yang menghasilkan LOW saat kosong dan HIGH saat mendeteksi logam.
Periksa tegangannya sebelum menghubungkan GPIO21. Jangan mencatu laser dari
GPIO16. Hanya gunakan input EN driver 3,3 V dengan pulldown eksternal.
Setelah pengaman berkas dan driver terverifikasi, `USE_LASER 1` mengaktifkan
EN saat sabuk berjalan atau kalibrasi, kecuali saat E-stop.

Urutan fisik mengikuti nomor pada gambar. Indeks perintah `$TES` dan `$GES`
tetap mengikuti kategori lama. Gunakan satu LJ12A3-4-Z/BY pada GPIO21.
GPIO5 dan GPIO33 dibiarkan kosong. Hanya soil moisture pada GPIO34
yang memicu pendorong organik.

Dengan daya aktuator dilepas, kirim `$CAL,ON`. Periksa `induktif=0` saat kosong
dan 1 saat ada logam. Catat `ldr_raw` untuk sabuk kosong dan kertas putih.
Atur `LDR_BRIGHT_RAW` di tengah dua pembacaan. Bawaan 2000 dari 4095
hanya titik awal. Jika nilai naik saat terang, ubah `LDR_BRIGHT_BELOW`
menjadi 0. Kompilasi ulang. LDR memakai median 5 sampel, histeresis
80 hitungan dan filter waktu.

### Sensor ultrasonik (di ESP32)

Sketch `PilahPintar_ESP32` membaca keempat HC-SR04 dan mengirim kapasitas
melalui koneksi Firebase yang sama dengan pemilah. Sensor tetap dibaca saat
konveyor berhenti. Gunakan satu ESP32 ini sebagai penulis data `bins`.

| Tempat sampah | TRIG | ECHO |
|---|---|---|
| 1 Logam | GPIO 18 | GPIO 19 |
| 2 Organik | GPIO 14 | GPIO 36 (VP) |
| 3 Recyclable | GPIO 13 | GPIO 39 (VN) |
| 4 Anorganik / sisa | GPIO 4 | GPIO 22 |

- **ECHO HY-SRF05/HC-SR04 bertegangan 5 V**, sedangkan pin ESP32 hanya tahan
  3,3 V. Pasang pembagi tegangan (ECHO → 1 kΩ → pin ESP32 → 2 kΩ → GND).
- Pasang sensor di tutup tempat sampah, menghadap ke bawah. Ukur jarak sensor
  ke dasar (kosong) dan ke garis "penuh", lalu isi `BIN_EMPTY_DISTANCE_CM` dan
  `BIN_FULL_DISTANCE_CM` di `config.h`. Nilai bawaan 46 cm untuk kosong dan
  13 cm untuk penuh.
- Setiap sensor diukur sekitar sekali per detik, tiga pulsa bergantian dengan
  jeda minimal 60 ms. Rentang bawaan 2–49 cm (jarak kosong + toleransi).
  Minimal dua pantulan harus cocok dalam 3 cm. Tiga sampel sah memakai
  median dan dua sampel sah memakai rata-rata.
- Jika pengukuran gagal, ESP32 melewati tong itu saat mengirim ke Firebase.
  Setelah lebih dari 30 detik tanpa data baru, aplikasi menandai nilai terakhir
  sebagai data lama dan mengeluarkannya dari ringkasan dan peringatan aktif.

### Motor konveyor dan tombol darurat (di STM32)

| STM32 | L298N | Fungsi |
|---|---|---|
| PB6 (PWM 20 kHz) | ENA | Kecepatan motor A, konveyor atas |
| PB12 / PB13 | IN1 / IN2 | Arah motor A |
| PB7 (PWM 20 kHz) | ENB | Kecepatan motor B, konveyor bawah |
| PB14 / PB15 | IN3 / IN4 | Arah motor B |
| PB8 | — | Kontak NC2 E-stop ke GND |
| PA0 | — | Tombol RESET (NO) ke GND; INPUT_PULLUP, debounce 50 ms (`PIN_LOCAL_RESET`) |
| GND | GND | Satukan dengan GND catu motor |

Lepas jumper ENA/ENB di modul L298N. Kecepatan diatur `MOTOR_A_DUTY` dan
`MOTOR_B_DUTY`; konveyor bawah sengaja lebih cepat supaya jarak antar sampah
bertambah saat pindah sabuk. Opsional: sensor arus ACS712 di PA1
(`USE_CURRENT_SENSE 1`).

---

## 3. Upload firmware

### ESP32 DevKitC V4 (Arduino IDE)

1. **Library Manager** → pasang:
   - **ArduinoJson** (Benoit Blanchon) versi 7.x
   - **ESP32Servo** (Kevin Harrington)
2. Buka `esp32/PilahPintar_ESP32/PilahPintar_ESP32.ino`.
3. Salin `secrets.example.h` menjadi `secrets.h` di folder yang sama, lalu isi
   Wi-Fi (2,4 GHz) dan data Firebase. `secrets.h` tidak ikut ter-commit.
   Untuk TelU-Connect, isi `WIFI_EAP_USERNAME` dan `WIFI_EAP_PASSWORD` dengan
   akun SSO di `secrets.h`. Nama pengguna kosong memilih hotspot pribadi.
   Kedua sketch menggunakan PEAP dan memeriksa CA serta domain RADIUS
   [IT Service Desk Telkom University](https://servicedesk.telkomuniversity.ac.id/faq/informasi-terkait-penggunaan-dan-panduan-kendala-tel-u-connect-tune/).
   Jika CA kampus berganti, perbarui `campus_wifi.h` di kedua folder.
   Jangan bagikan file hasil kompilasi karena berisi kredensial perangkat.
4. **Tools**:
   - Board: **ESP32 Dev Module**
   - Flash Size: **4MB (32Mb)**
   - Partition Scheme untuk firmware Bluetooth: **Huge APP (3MB No OTA/1MB SPIFFS)**.
     Gunakan core **esp32 by Espressif Systems 3.3.12** dengan pustaka BLE bawaan.
     Pilih **Core Debug Level → None** supaya log debug BLE tidak merekam isi paket.
5. Upload. Jika upload macet di "Connecting...", tahan tombol **BOOT** di board
   sampai upload mulai.
6. Buka **Serial Monitor** pada **115200 baud**, line ending **Newline**.
   Setiap 10 detik akan muncul status seperti ini:

   ```
   [INFO] wifi=ok fb=ok stm=ok sistem=ON konveyor=RUN antrean=0
          memori     heap_min=...  stack_jaringan_min=... byte
          organik    jarak=26.4 cm  kapasitas=39.4%
          ...
          pemilah    sharp_ir=ok item_di_sabuk=1
   ```

### Mengatur Wi-Fi ESP32 lewat Bluetooth di Android

Fitur ini memerlukan aplikasi PilahPintar versi Firebase build 4 atau lebih baru dan
firmware ESP32 yang memuat `wifi_setup.cpp`. STM32 tidak perlu diperbarui.
Konfigurasi di `secrets.h` tetap menjadi pilihan awal dan dapat dipulihkan.

1. Hentikan alat dan tunggu `antrean=0` di Serial Monitor. Lepas daya motor dan
   servo sesuai prosedur tim. Mode pengaturan memulai ulang ESP32 sehingga
   kejadian yang masih dalam antrean RAM akan hilang.
2. Aktifkan Bluetooth HP. Buka **PilahPintar → Pengaturan → Wi-Fi ESP32**.
3. Buka Serial Monitor 115200 untuk pemasangan pertama. Tekan dan lepas **EN**.
   Dalam tiga detik setelah mulai, tahan **BOOT** sekitar satu detik dan lepas.
   Jangan tahan BOOT saat menekan EN karena papan akan masuk mode unggah.
4. Tunggu pemindaian Wi-Fi selesai. Baris `[SETUP]` menampilkan nama
   `PilahPintar-XXXX` dan PIN enam digit baru untuk sesi ini. Rahasiakan PIN.
   Jangan masukkan PIN atau sandi dalam bukti pengujian. Bluetooth aktif selama
   tiga menit. Pengukuran, kendali, dan koneksi Firebase berhenti selama mode ini.
5. Ketuk **Cari ESP32**, izinkan akses perangkat sekitar, pilih nama yang sama,
   dan masukkan PIN dari papan di dialog pemasangan Android jika diminta.
   Pada Android 11 atau lebih lama, izinkan dan aktifkan lokasi saat mencari.
6. Pilih Wi-Fi pribadi 2,4 GHz dengan WPA2 atau masukkan SSID secara manual.
   Masukkan sandi dan ketuk **Hubungkan Wi-Fi**. SSID maksimal 32 byte dan
   sandi 8–63 byte. Jika salah, coba lagi selama jendela pengaturan masih aktif.
   Daftar jaringan diambil sekali saat memasuki mode ini.
7. ESP32 menyimpan satu profil di NVS setelah berhasil terhubung ke Wi-Fi.
   Profil sebelumnya tetap berlaku bila percobaan gagal. Setelah berhasil atau
   jika waktu habis, papan mulai ulang dan Bluetooth mati. Periksa
   `wifi=ok fb=ok` dan waktu data terbaru di aplikasi. Ubah posisi papan di
   bawah sensor untuk mengecek Dashboard. Koneksi Wi-Fi saja belum membuktikan
   Firebase dapat diakses.

**Pemulihan.** Ulangi pemasangan lalu pilih **Pulihkan Wi-Fi bawaan** untuk
menghapus profil aplikasi dan kembali ke pengaturan firmware, termasuk PEAP
kampus jika telah dikonfigurasi. Login portal dan akun SSO tidak didukung
dari formulir HP. Jika pemasangan Android gagal setelah NVS dihapus, lupakan
pasangan lama di HP, buka mode pengaturan lagi, lalu gunakan PIN baru.
Jangan hapus NVS hanya untuk mengganti jaringan. Pada konfigurasi standar,
profil Wi-Fi di NVS tidak dilindungi enkripsi flash. Batasi akses fisik
ke papan dan jangan bagikan berkas biner firmware.

### STM32 Black Pill (Arduino IDE + STM32duino)

1. **Tools → Board → STM32 MCU based boards → Generic STM32F4 series**.
2. **Board part number: BlackPill F411CE**.
3. **Upload method**: *STM32CubeProgrammer (DFU)*. Masuk mode DFU dengan
   menahan **BOOT0**, menekan **NRST**, lalu melepas BOOT0. Bisa juga lewat
   *SWD* memakai ST-Link. STM32CubeProgrammer harus sudah terpasang.
4. Buka `stm32/PilahPintar_STM32/PilahPintar_STM32.ino` → Upload.
5. LED biru (PC13): kedip lambat = siaga, menyala = konveyor berjalan, kedip
   cepat = gangguan.
6. `USE_ESTOP` sudah aktif. Selama tombol E-stop belum terpasang, START
   ditolak dengan `$NAK,START,ESTOP`. Pasang kontak NC2 antara PB8 dan GND.
7. `REQUIRE_LOCAL_RESET` sudah aktif. Setelah E-stop dilepas, tekan tombol
   KEY/RESET (PA0) sebelum START. Isi 0 untuk kembali ke perilaku lama
   (START dari aplikasi sekaligus mereset gangguan).

---

## 4. Protokol UART ESP32 ↔ STM32 & cara parsing

### Kendali dari ESP32 tanpa Wi-Fi

Buka Serial Monitor **ESP32** pada 115200 baud dengan akhiran Newline.
Simulasi STM32 dan laporan uji USB memerlukan `DEBUG_INJECT_FROM_USB 1`
pada build uji terisolasi. Nilai bawaan 0.
Ketik satu perintah per baris. ESP32 menambahkan checksum pada kabel UART.

| Perintah USB | Hasil |
|---|---|
| `$PING` | Minta status terbaru. Contoh balasan di konsol `[STM] STOP gangguan=0`. |
| `$CMD,START` | Tunggu pemulihan pendorong bila perlu, lalu minta STM32 menjalankan konveyor. |
| `$CMD,STOP` | Batalkan START yang menunggu dan kirim STOP ke STM32. |

Perintah USB memakai jalur kendali yang sama dengan aplikasi. Konsol mencetak
`[USB]` diikuti perintah dan hasilnya. Hanya perintah aplikasi yang menulis
hasil ke `commands/latest`. Status aktual berasal dari `$STS` STM32.

### Format frame

```
$TIPE,field1,field2*CS\n
```

- Diawali `$` dan diakhiri `\n`. Field dipisah koma.
- `CS` = XOR semua byte di antara `$` dan `*`, ditulis dua digit hex.
  Contoh: XOR dari `CMD,START` = `0x26` → frame `$CMD,START*26`.
- Checksum **wajib** (`PP_ALLOW_NO_CHECKSUM 0` di kedua board). Frame tanpa
  `*CS` atau dengan checksum salah dibuang, sehingga derau motor pada kabel
  UART tidak bisa menjalankan perintah yang rusak. Semua pengirim memakai
  `pp_build()`, yang selalu menambahkan checksum.
- Pengecualian hanya konsol USB ESP32 (Serial Monitor), supaya perintah
  seperti `$CAL,ON` atau `$CMD,START` bisa diketik manual. Simulasi balasan
  STM32 melalui USB hanya aktif dalam mode `$SIM,ON`. Terminal USB-TTL
  yang tersambung ke UART STM32 harus mengetik checksum, misalnya
  `$CMD,START*26`, `$CMD,STOP*7E`, `$PING*10`.

### Daftar pesan

| Arah | Frame | Arti |
|---|---|---|
| ESP32 → STM32 | `$CMD,START` | Jalankan konveyor. Gangguan link putus ikut direset; tombol darurat dan arus berlebih hanya bisa direset dengan tombol RESET lokal |
| ESP32 → STM32 | `$CMD,STOP` | Hentikan konveyor |
| ESP32 → STM32 | `$PING` | Poll tiap 1 detik saat tersambung. STM32 langsung mengirim `$STS`. |
| STM32 → ESP32 | `$ACK,START` / `$ACK,STOP` | Perintah dijalankan |
| STM32 → ESP32 | `$NAK,START,ESTOP` | Ditolak: tombol darurat masih ditekan |
| STM32 → ESP32 | `$NAK,START,LOCAL_RESET` | Ditolak: gangguan terkunci, tekan tombol RESET di mesin |
| STM32 → ESP32 | `$STS,RUN,0` | Status tiap 1 detik: `RUN`/`STOP`, lalu kode gangguan |
| STM32 → ESP32 | `$SRT,logam,OK,Kaleng minuman` | Opsional, jika pemilahan dilakukan STM32 |

Kode gangguan: `0` normal · `1` arus berlebih · `2` macet ·
`3` tombol darurat · `4` STM32 kehilangan sinyal ESP32 · `5` tombol darurat
sudah dilepas, menunggu RESET lokal. ESP32 mengubah kode ini menjadi teks di
`system_status.error`, misalnya "Tombol darurat ditekan". Alasan `$NAK`
diteruskan ke `commands/latest/reason` (`ESTOP`, `LOCAL_RESET`), ditambah alasan
dari ESP32 sendiri: `STM_OFFLINE`, `NO_REPLY`, `EXPIRED`, `UNKNOWN`, `CANCELLED`.
Setelah lebih dari 3 detik tanpa `$STS` sah, ESP32 membatalkan pemulihan,
mengirim STOP, lalu menghentikan polling otomatis sampai status kembali.
STM32 tetap mengirim status berkala dan menghentikan konveyor setelah
lebih dari 5 detik tanpa PING atau perintah yang sah.

### Cara parsing (kode yang sama di kedua board)

`pp_protocol.c` / `.h` identik di kedua folder firmware. Parsing dilakukan
**byte per byte**, sehingga tidak memblok dan tahan terhadap noise:

```
'$' → mulai frame baru (sisa frame lama dibuang)
byte biasa → simpan ke buffer (maks. 96 karakter)
'\n' → pisahkan "*CS", cek checksum, pecah per koma → pp_msg_t
```

Pemakaian di `loop()`:

```cpp
pp_reader_t reader;               // pp_reader_init(&reader) di setup()

while (port.available()) {
  pp_msg_t msg;
  if (pp_reader_feed(&reader, port.read(), &msg) == PP_MSG) {
    if (pp_is(&msg, "STS")) {
      bool jalan = strcmp(pp_field(&msg, 0), "RUN") == 0;
      int gangguan = atoi(pp_field(&msg, 1));
      // ...
    }
  }
}
```

Mengirim frame:

```cpp
const char *f[] = {"START"};
char buf[64];
size_t n = pp_build(buf, sizeof buf, "CMD", f, 1);   // "$CMD,START*26\n"
Serial2.write((const uint8_t *)buf, n);
```

Uji protokol dan aturan klasifikasi di PC tanpa board:

```bash
gcc -std=c99 -Wall -o test_protocol firmware/test/test_protocol.c firmware/esp32/PilahPintar_ESP32/pp_protocol.c
```

Salinan STM32 harus identik; uji juga dengan
`firmware/stm32/PilahPintar_STM32/pp_protocol.c` sebagai pengganti file kedua.

```bash
gcc -std=c99 -Wall -o test_sort_rules firmware/test/test_sort_rules.c firmware/esp32/PilahPintar_ESP32/sort_rules.c
```

---

## 5. Data ESP32 ↔ Firebase & cara parsing

ESP32 memakai **REST API** Firebase lewat HTTPS (`firebase_rtdb.cpp`) dan
**ArduinoJson** untuk membuat dan membaca JSON. Setiap path ditambah
`.json?auth=<token>`. Token didapat dari login akun perangkat dan diperbarui
otomatis setiap jam.

| Node | Operasi ESP32 | Kapan | Contoh JSON |
|---|---|---|---|
| `system_status` | `PATCH` | tiap 5 dtk + saat status berubah | `{"system_status":"ON","conveyor_status":"RUNNING","connection_status":"CONNECTED","last_updated":{".sv":"timestamp"},"error":""}` |
| `bins` | `PATCH` multi-path | tiap 10 dtk, atau jika berubah ≥ 1 poin persentase | `{"organik/capacity_percentage":64.8,"organik/status":"NORMAL","organik/last_updated":{".sv":"timestamp"}, ...}` |
| `sortings` | `POST` (push ID otomatis) | setiap item dipilah | `{"category":"logam","status":"SUCCESS","item":"Logam (induktif)","timestamp":1759556601000}` |
| `commands/latest` | `GET` dengan ETag, `PUT` dengan If-Match | polling tiap 1 dtk | `{"command":"START","issued_at":1759556600000,"status":"PENDING"}` |
| `settings` | `GET` tiap 60 dtk | — | `{"almost_full_threshold":70,"full_threshold":90,...}` |

`{".sv":"timestamp"}` diganti oleh server Firebase menjadi waktu server
(epoch milidetik), sehingga jam ESP32 dan jam HP tidak perlu sama persis.
Laporan pemilahan memakai waktu NTP saat kejadian. Jika Wi-Fi putus, laporan
disimpan di antrean RAM (`SORT_QUEUE_SIZE`, 256 item) dan dikirim setelah
koneksi pulih. Jika penuh, yang terlama dibuang. Antrean hilang jika ESP32
restart.

Semua request berjalan di task `network`, terpisah dari `loop()` yang mengurus
UART dan `$PING`. Jaringan yang macet tidak lagi menghentikan konveyor. Batas
waktunya di `config.h`: sambung 8 detik, handshake TLS 10 detik, respons 8 detik.

### Alur START / STOP

```
Aplikasi            Firebase                     ESP32                      STM32
   │ tekan START       │                            │                          │
   ├─ set ───────────► commands/latest {PENDING}    │                          │
   │                   │ ◄──── GET (tiap 1 dtk) ────┤                          │
   │                   │ ◄──── PUT status=ACK ──────┤ masuk antrean lokal      │
   │                   │                            ├──── $CMD,START ────────► │ motor soft start
   │                   │                            │ ◄─── $ACK,START ─────────┤
   │                   │ ◄──── GET + ETag ──────────┤                          │
   │                   │ ◄──── PUT status=DONE ─────┤                          │
   │                   │ ◄──── system_status ON/RUNNING                        │
   │ ◄── stream ───────┤                            │                          │
   │ "Sistem berjalan — konveyor RUNNING."           │                          │
```

Jika E-stop terjadi saat pendorong maju, ESP32 memperkirakan waktu mundur
sesuai bagian gerakan maju yang telah ditempuh. Jika sudah mundur, hanya
sisa waktu mundur yang dipakai. Pemulihan dimulai saat START, sebelum ESP32
mengirim `$CMD,START`. STOP membatalkan START yang menunggu, menghentikan
pemulihan, dan menyimpan sisa gerakan untuk START berikutnya. Dorongan biasa
yang sudah dimulai tetap diselesaikan saat STOP.

ESP32 mencocokkan `command` dan `issued_at` sebelum menulis hasil. Setiap
perubahan status memakai versi (ETag) dari GET terakhir. Bila perintah
berganti sebelum PUT, Firebase menolak penulisan lama dengan HTTP 412.

Perintah yang lebih tua dari 30 detik diabaikan (`FAILED`, reason `EXPIRED`),
supaya ESP32 yang baru menyala tidak menjalankan perintah lama. Selama jam NTP
belum sinkron, START hanya diterima jika muncul setelah polling berhasil
sebelumnya (paling lama 30 detik lalu); START yang sudah ada saat alat menyala
ditolak `EXPIRED`, tekan START lagi. Saat jam belum sinkron, STOP tetap diteruskan. Jika STM32
membalas `$NAK`, ESP32 menulis `status=FAILED` beserta `reason` (mis.
`LOCAL_RESET`) dan aplikasi langsung menampilkan pesannya tanpa menunggu batas
waktu. Aplikasi menunggu
`system_status` berubah paling lama 15 detik.

Cara ESP32 mem-*parsing* perintah (potongan `handleCommandJson`):

```cpp
JsonDocument doc;
deserializeJson(doc, body);                     // body = respons GET
const char *status  = doc["status"]  | "";
const char *command = doc["command"] | "";
uint64_t issuedAt   = doc["issued_at"] | (uint64_t)0;
if (strcmp(status, "PENDING") == 0) { /* teruskan ke STM32 */ }
```

### Laporan pemilahan

Setiap hasil dari pemilah (bagian 6) dikirim lewat `laporkanPemilahan()`.
Fungsi ini juga bisa dipanggil sendiri, atau lewat pesan `$SRT` dari STM32 /
Serial Monitor:

```cpp
laporkanPemilahan(KATEGORI_LOGAM, true, "Kaleng minuman");
laporkanPemilahan(KATEGORI_ANORGANIK, false);   // gagal dipilah
```

Kategori harus salah satu dari `organik`, `recyclable`, `logam`, atau
`anorganik`, karena aplikasi memakai kunci yang sama.

---

## 6. Logika pemilahan & kalibrasi

Pemilahan ada di `sorter.cpp` (alur dan waktu) dan `sort_rules.c` (aturan
klasifikasi). Pemilah berjalan sebagai task FreeRTOS sendiri di **core 1**
dengan prioritas 20 (`SORTER_TASK_CORE`, `SORTER_TASK_PRIORITY`) dan memeriksa
sensor tiap 5 ms. Wi-Fi dan lwIP Arduino-ESP32 berjalan di core 0, sedangkan
`loop()` (UART, ultrasonik; prioritas 2) dan task `network` (HTTPS ke Firebase;
prioritas 1) berjalan di core 1, jadi request jaringan yang memblok tidak bisa
menunda tick pemilah.

Bukti di pengujian: dalam mode normal, ESP32 mencetak satu baris CSV tiap
10 detik (`SORTER_JITTER_LOG 1`):

```
JIT,epoch_ms,millis,ticks,max_period_us,max_late_us,max_exec_us,late_over_1ms
```

`max_late_us` = selisih terburuk periode terhadap 5000 µs, `max_exec_us` =
waktu eksekusi `tick()` terlama, `late_over_1ms` = jumlah tick yang terlambat
lebih dari 1 ms. Rekam selama Wi-Fi sibuk (heartbeat, polling perintah,
laporan pemilahan) untuk menunjukkan jitter tetap kecil. Pemilah hanya bekerja saat STM32
melaporkan konveyor berjalan.

Ada dua mode, dipilih dengan `SORT_MODE_PER_SENSOR` di `config.h`.

Pada kedua mode, tiap kanal harus aktif terus selama 20 ms
(`STATION_MIN_ACTIVE_MS`). Pulsa pendek yang terpisah tidak digabung.
Kanal yang aktif lebih dari 5 detik diabaikan sampai bebas selama 150 ms.
Sharp IR dan soil memakai median lima pembacaan. Nilai soil 0 diabaikan.
Gunakan `$CAL,ON` untuk memeriksa respons terhadap sampel asli.

### Antrean servo ESP32

Pemilahan, tes manual, dan pemulihan setelah E-stop berbagi satu giliran.
Setelan awal satu siklus adalah maju 500 ms, netral 100 ms, mundur 500 ms,
lalu netral 60 ms sebelum PWM dilepas. Dengan jeda `SERVO_REST_MS` (120 ms)
setelah PWM dilepas, jarak antarawal gerakan minimal 1.280 ms. Ini berlaku untuk
semua pendorong, termasuk dua permintaan berurutan pada servo yang sama.

- Saat sabuk bergerak, permintaan otomatis yang sudah jatuh tempo mendapat
  prioritas atas tes manual. Permintaan yang terlambat lebih dari
  `PUSH_LATE_TOLERANCE_MS` (150 ms) dilaporkan gagal agar pendorong tidak
  mengenai benda berikutnya. Beri jarak antarbarang saat pengujian.
- Uji dengan sabuk berhenti. Kirim `$TES,1`, `$TES,0`, dan `$TES,2` di tiga
  baris terpisah dalam satu detik. Periksa log `[TES]` dan gerakan logam,
  organik, lalu recyclable. Pastikan setiap servo berhenti sebelum yang
  berikutnya bergerak. `$TES` dan `$GES` berbagi antrean FIFO dengan kapasitas
  delapan perintah tunggu. Perintah tambahan ditolak saat penuh.
- Perintah STOP membatalkan tes yang menunggu. E-stop juga melepas PWM
  aktif dan menyimpan perkiraan sisa gerakan mundur untuk pemulihan saat START.

### Mode satu sensor, satu servo (`SORT_MODE_PER_SENSOR 1`, bawaan)

Setiap servo punya sensor sendiri yang dipasang tepat **sebelum** servonya,
dengan urutan di sepanjang sabuk:

```
corong → [induktif]→servo logam → [soil moisture]→servo organik
       → [Sharp IR + LDR/laser]→servo recyclable → ujung sabuk (anorganik & lainnya)
```

| Stasiun | Sensor pemicu | Servo | Syarat |
|---|---|---|---|
| 1 | Induktif PNP | Logam, GPIO 26 | aktif ≥ `STATION_MIN_ACTIVE_MS` |
| 2 | Soil moisture (≤ `SOIL_WET_RAW`) | Organik, GPIO 27 | aktif ≥ `STATION_MIN_ACTIVE_MS` |
| 3 | Sharp IR (samping, setinggi ±45 mm) **atau** LDR + laser terang (±15 mm) | Recyclable, GPIO 23 | sinar Sharp terpotong (botol) atau pantulan laser kuat (kertas), ≥ `STATION_MIN_ACTIVE_MS` |
| 4 | Tidak ada sensor (ujung sabuk) | tidak ada | anorganik & sampah lain yang tidak terdeteksi; jatuh di ujung sabuk, **tidak tercatat** di aplikasi |

Semua sensor dipasang di **satu sisi**, yaitu dinding tempat crank slider
berada. Dinding penyempit harus mengarahkan setiap sampah agar bergesekan
dengan dinding sisi sensor; tempat sampah ada di sisi seberang.

Servo bergerak pada `saat terdeteksi + STATION_*_SENSOR_TO_PUSHER_MM ÷
BELT_SPEED_MM_S`. Isi jarak itu dengan jarak sensor ke tengah pendoronginya;
isi `0` jika sensor tepat di depan pendorong. Servo tetap bergerak
bergiliran. Stasiun logam sengaja paling depan: kaleng sudah terdorong
sebelum sampai ke sensor kelembapan di stasiun organik.
Setel ambang LDR agar kertas putih menghasilkan `ldr=1` dan sabuk kosong `ldr=0`.

Saat `$CAL,ON`, setiap deteksi mencetak `[STASIUN] ...` dan baris
`CSV,servo,lama_ms,tinggi_mm,ldr_terang,induktif,soil_raw`.

### Mode zona gabungan (`SORT_MODE_PER_SENSOR 0`): alur satu item

1. Item masuk zona sensor: salah satu sensor aktif (Sharp IR melihat benda,
   induktif HIGH atau soil moisture ≤ `SOIL_WET_RAW`).
2. Selama di zona, ciri dikumpulkan: tinggi maksimum dari Sharp IR, pantulan
   laser dari LDR, induktif, dan soil moisture terendah.
3. Setelah semua sensor tidak aktif selama `ITEM_GAP_MS` (150 ms), item
   diklasifikasi.
4. Pendorong digerakkan saat item tepat di depannya:
   `waktu = tengah item di zona + jarak pendorong ÷ BELT_SPEED_MM_S`.
   Anorganik tidak didorong dan jatuh di ujung sabuk.
5. Hasil dikirim ke aplikasi. Kolom `item` berisi alasan klasifikasi, misalnya
   "Logam (induktif)" atau "Botol (tinggi)".

Sampah yang tidak terbaca sensor mana pun ikut jatuh di ujung sabuk ke
tempat sampah anorganik.

### Aturan klasifikasi (`sort_rules.c`)

Aturan pertama yang cocok dipakai:

| Urutan | Syarat | Kategori |
|---|---|---|
| 1 | Induktif aktif | logam |
| 2 | Soil moisture ≤ `SOIL_WET_RAW` | organik |
| 3 | Tinggi ≥ `BOTTLE_MIN_HEIGHT_MM` dan LDR terang (`STYROFOAM_BY_LDR 1`) | anorganik (styrofoam) |
| 4 | Tinggi ≥ `BOTTLE_MIN_HEIGHT_MM` | recyclable (botol) |
| 5 | Tinggi ≤ `PAPER_MAX_HEIGHT_MM` dan LDR terang (`PAPER_BY_LDR 1`) | recyclable (kertas) |
| 6 | Selain itu | anorganik (residu) |

Aturan styrofoam dan kertas **mati secara bawaan** (`0`), karena ambang LDR
hanya bisa disetel di alat Anda (ambang ADC LDR). Sebelum
dikalibrasi, kertas akan masuk anorganik.

### Cek sensor soil moisture saja

Sketch [`esp32/SoilMoistureTest`](esp32/SoilMoistureTest/SoilMoistureTest.ino)
hanya butuh board ESP32 dan sensor soil (VCC 3V3, GND, AOUT ke GPIO 34),
tanpa Wi-Fi atau sensor lain. Buka di Arduino IDE, pilih board **ESP32 Dev
Module**, upload, lalu buka Serial Monitor 115200 baud:

```
raw=2874 (2861-2890)  2342 mV  basah   1%  kering            | sesi min=2860 maks=2890
raw=1612 (1598-1630)  1325 mV  basah  93%  BASAH -> organik  | sesi min=1598 maks=2890
```

- Tempelkan sensor ke sampah kering, ketik `k` + Enter. Lalu tempelkan ke
  sisa makanan basah, ketik `b` + Enter. Sketch menyarankan nilai
  `SOIL_WET_RAW` untuk `config.h`.
- Peringatan `!!` muncul jika kabel AOUT lepas (nilai melompat-lompat), AOUT
  tersambung ke GND (~0), atau sensor diberi 5 V (mentok 4095).
- Ketik `p` untuk tampilan grafik di **Tools → Serial Plotter**.

### Langkah kalibrasi

1. **Ukur geometri** dan isi di `config.h` ESP32:
   - `BELT_SPEED_MM_S`: tandai sabuk bawah, jalankan konveyor, ukur jarak
     tempuhnya dalam 10 detik lalu bagi 10. Ukur ulang setiap kali
     `MOTOR_B_DUTY` di STM32 diubah.
   - `PUSHER_*_DISTANCE_MM` dan `BELT_END_DISTANCE_MM`: jarak dari tengah zona
     sensor ke tengah tiap pendorong dan ke ujung sabuk.
2. **Kalibrasi gerak bolak-balik** (MG996R 360°). Satu dorongan menargetkan
   0° → 180° → 0° dengan membalik arah. Tanpa sensor posisi, sudut bergantung
   pada waktu, beban dan tegangan. Uji setiap servo dengan sabuk berhenti.
   1. Putuskan daya alat. Pastikan pendorong mundur penuh dan tandai posisi
      awal serta titik 180° pada mekanisme. ESP32 menganggap posisi saat
      dinyalakan sebagai 0°.
   2. Setelah area gerak kosong, nyalakan alat dan kirim `$TES,<n>` sekali
      (0 organik, 1 logam, 2 recyclable). Amati titik balik dan posisi akhir.
   3. Jika arah maju terbalik, ubah `SERVO_*_RUN_US` dari 2000 ke 1000.
      Pulsa mundur dihitung otomatis di sisi lain `SERVO_NEUTRAL_US`.
   4. Di `config.h`, kurangi `SERVO_*_PUSH_MS` jika titik balik melewati 180°,
      atau tambah jika kurang. Setelah itu sesuaikan `SERVO_*_RETURN_MS`
      hingga berhenti di tanda awal. Unggah ulang setelah mengubah setelan.
   5. Ulangi beberapa siklus untuk memeriksa pergeseran. `$GES,<n>,<ms>`
      hanya untuk koreksi manual singkat searah maju, tanpa gerak balik.
      Periksa kembali posisi jika koreksi terputus oleh E-stop.
3. **Mode kalibrasi**: ketik `$CAL,ON`. Tiap 250 ms muncul nilai mentah:

   ```
   [CAL] sharp=302mm (kosong) 980mV | ldr=0 induktif=0 soil=2875 ldr_raw=3100
   ```

   Saat sabuk kosong, isi `SHARP_SIDE_EMPTY_DISTANCE_MM` dengan nilai `sharp=`
   (mode samping; mode atas: `SHARP_BELT_DISTANCE_MM`). Lewatkan botol: harus
   muncul `TERPOTONG`; kresek pipih: tetap `kosong`. Lalu
   pastikan induktif 0. Letakkan kertas putih di
   pencahayaan uji lalu setel ambang ADC LDR sampai `ldr=1`; dengan
   kresek atau plastik bening harus kembali `ldr=0`. Jika jarak Sharp IR
   meleset dari penggaris, sesuaikan `SHARP_CURVE_A` / `SHARP_CURVE_B`.
4. **Kumpulkan data**: lewatkan 10–20 sampel per kategori melalui zona sensor
   (dengan konveyor berjalan, atau digeser dengan tangan saat konveyor diam).
   Contoh keluaran untuk mode zona gabungan (`SORT_MODE_PER_SENSOR 0`)

   ```
   CSV,lama_ms,tinggi_mm,ldr_terang,induktif,soil_raw,kategori,alasan
   CSV,420,62,0,0,2810,recyclable,Botol (tinggi)
   ```

   Kolomnya: lama di zona (ms), tinggi (mm), LDR terang, induktif,
   soil terendah, kategori, alasan. Salin semua baris `CSV,` ke
   Excel, lalu tentukan ambang yang paling memisahkan kategori, misalnya
   tinggi botol vs gelas plastik. **Pakai sampel yang berbeda** untuk uji akurasi
   100 sampel nanti.
5. Isi ambang di `config.h`, upload ulang, lalu ketik `$CAL,OFF`.

Setiap item juga mencetak `[ITEM] ... keputusan N ms setelah item lewat`,
yang bisa dipakai sebagai data uji waktu deteksi (FR-01).

### Waktu dorongan

Pendorong maju penuh setelah `SERVO_*_PUSH_MS` (bawaan 0,5 detik). Atur
`STATION_*_SENSOR_TO_PUSHER_MM` di alat sampai dorongan mengenai tengah sampah,
dan beri jarak waktu antarbarang lebih dari satu siklus termasuk jeda.

---

## 7. Cara aplikasi mem-parsing data

Aplikasi berlangganan setiap node secara real-time (`onValue`) di
`lib/data/firebase/firebase_trash_repository.dart`, lalu mengubah JSON
menjadi model Dart:

| Node | Model | File |
|---|---|---|
| `system_status` | `SystemStatus.fromMap` | `lib/models/system_status.dart` |
| `bins/*` | `WasteBin.tryFromMap` | `lib/models/waste_bin.dart` |
| `sortings/*` | `WasteSorting.tryFromMap` | `lib/models/waste_sorting.dart` |
| `commands/latest` | `CommandRecord.tryFromMap` | `lib/models/system_command.dart` |
| `settings` | `AppSettings.fromMap` | `lib/models/app_settings.dart` |

Parsing dibuat toleran (`lib/models/parsing.dart`):

- Angka boleh `int`, `double`, atau string.
- Timestamp boleh dalam detik atau milidetik.
- Kategori menerima alias bahasa Inggris (`metal`, `organic`, `residual`).
- `error` kosong dianggap normal.

Data yang tidak lengkap dilewati, bukan membuat aplikasi crash.
[`test/firmware_contract_test.dart`](../test/firmware_contract_test.dart)
memastikan JSON persis seperti yang dikirim firmware terbaca dengan benar.

Aplikasi menganggap perangkat **offline** jika `system_status.last_updated`
lebih tua dari 15 detik. Karena itu heartbeat 5 detik di ESP32 wajib ada.

---

## 8. Uji bertahap (disarankan)

**Tahap 1: ESP32 + aplikasi, tanpa STM32.**

1. Upload firmware ESP32 dan buka Serial Monitor.
2. Ketik `$SIM,ON`. ESP32 kini membalas perintah seolah STM32 tersambung
   ("STM32 virtual").
3. Di aplikasi: Dashboard menjadi **ONLINE**. Tekan START/STOP; status harus
   berubah dalam 1–2 detik.
4. Ketik `$SRT,recyclable,OK,Botol plastik`. Item ini harus muncul di
   Aktivitas Terbaru dan statistik bertambah.
5. Tutup sensor ultrasonik dengan tangan; kartu kapasitas harus naik.

**Tahap 2: pemilah di meja, tanpa STM32.**

1. Ketik `$CAL,ON`. Gerakkan kaleng, sisa makanan, dan botol di bawah zona
   sensor dengan tangan; baris `[ITEM]` dan `CSV,` harus muncul dengan
   kategori yang masuk akal.
2. Ketik `$TES,0`, `$TES,1`, `$TES,2`; tiap pendorong harus maju lalu
   mundur dan berhenti di tanda posisi awal (bagian 6 langkah 2).
3. Ketik `$SIM,ON` lalu tekan START di aplikasi. Pemilah kini aktif seolah
   sabuk berjalan: lewatkan sampah dengan tangan, dan pendorong yang sesuai
   bergerak setelah jeda jarak ÷ kecepatan sabuk. Hasilnya muncul di aplikasi.

**Tahap 3: STM32 sendiri.**

1. Sambungkan adaptor USB-TTL ke PA2/PA3 dan buka terminal serial 115200.
   Pasang kontak NC2 E-stop antara PB8 dan GND.
2. Ketik `$CMD,START*26`; kedua motor berputar perlahan naik (soft start) dan
   STM32 membalas `$ACK,START`, lalu `$STS,RUN,0` tiap detik.
   Checksum wajib: ketik `$CMD,START*26` (bukan `$CMD,START`).
3. Tekan E-stop: motor berhenti dan muncul
   `$STS,STOP,3`. Lepaskan E-stop: muncul `$STS,STOP,5` dan `$CMD,START*26` dibalas
   `$NAK,START,LOCAL_RESET`. Tekan tombol KEY/RESET (PA0): muncul
   `$STS,STOP,0`, motor tetap diam, lalu `$CMD,START*26` diterima.
4. Tanpa `$PING*10`, motor berhenti setelah 5 detik dengan `$STS,STOP,4`. Ini
   memang perilaku keamanannya. Untuk uji lebih lama, kirim `$PING*10` setiap detik.

**Tahap 4: semua tersambung.** Hentikan simulasi dengan `$CMD,STOP`, tunggu
status STOP, lalu ketik `$SIM,OFF` di Serial Monitor ESP32. Sambungkan UART,
periksa `$PING`, lalu uji START/STOP dari ESP32 dan aplikasi, pemilahan dengan sabuk
berjalan, dan tombol darurat. Saat E-stop ditekan, aplikasi menampilkan
"Tombol darurat ditekan" dan item yang masih di sabuk dilaporkan gagal. Setelah
E-stop dilepas, START dari aplikasi harus menampilkan "Reset tombol di mesin
diperlukan" sampai tombol RESET ditekan.

Uji juga E-stop **saat pendorong sedang maju**: lepaskan tombol lalu tekan RESET;
pendorong harus tetap diam. Setelah START, pendorong harus langsung mundur
ke arah tanda posisi awal sebelum sabuk berjalan.

---

## 9. Masalah umum

| Gejala | Penyebab & solusi |
|---|---|
| Aplikasi tetap "Menunggu koneksi ke perangkat." | ESP32 belum pernah menulis `system_status`. Lihat Serial Monitor: Wi-Fi gagal? Login Firebase gagal (`fb=belum`)? |
| `Login Firebase gagal (... 400 ...)` | Email/password akun perangkat salah, atau Email/Password belum di-enable di Authentication |
| `PATCH 401` / `Permission denied` | Rules belum dipublish, ESP32 belum login, atau UID akun ESP32 belum ada di `/devices` |
| Aplikasi "Offline" padahal ESP32 menyala | Heartbeat gagal terkirim, cek pesan `[FB] heartbeat gagal`. Pastikan Wi-Fi 2,4 GHz |
| Error "STM32 tidak merespons" | Kabel TX/RX tertukar, GND tidak tersambung, atau baud rate berbeda |
| Kapasitas selalu 0% atau 100% | Kalibrasi `BIN_EMPTY_DISTANCE_CM` / `BIN_FULL_DISTANCE_CM`; lihat nilai `jarak=` di Serial Monitor |
| Kapasitas tidak muncul ("Data unavailable") | Sensor tidak terbaca (`sensor belum terbaca`), periksa wiring dan pembagi tegangan ECHO |
| Perintah START "FAILED" | STM32 tidak membalas `$ACK` dalam 3 detik (`NO_REPLY`), tombol darurat aktif (`ESTOP`), atau menunggu reset lokal (`LOCAL_RESET`) |
| Aplikasi selalu "Tombol darurat ditekan" | Tombol E-stop belum terpasang atau kontak NC2 putus. Periksa kabel PB8–GND; lepaskan tombol (putar), tekan RESET (PA0), lalu START |
| "Reset tombol di mesin diperlukan" | Gangguan tombol darurat/arus berlebih masih terkunci. Pastikan sabuk aman, tekan tombol RESET (PA0) di mesin, lalu START |
| `[STM] frame ditolak (kode 2)` | Frame UART tanpa checksum atau checksum salah. Periksa GND bersama dan jauhkan kabel UART dari kabel motor |
| `sharp_ir=GAGAL` / `sharp=--` terus | Cek VCC 5 V, GND, dan kabel output ke GPIO 32. Pastikan sensor ≥ 10 cm dari sabuk (di bawah 10 cm kurvanya berbalik) |
| `[CAL] ldr=1` terus | Setel ambang ADC LDR sampai 0 saat tidak ada benda; pastikan tudung LDR menghalangi cahaya ruangan |
| `[CAL] induktif=1` terus padahal tidak ada benda | Cek level idle konverter PNP dan apakah sensor mendeteksi rangka besi di dekatnya |
| `sensor aktif terus > 5000 ms` | Ada sampah tersangkut, sisa makanan menempel di sensor soil, atau ambang salah. Sensor itu diabaikan sampai normal kembali |
| `terlambat ... ke pendorong` | Item baru selesai diklasifikasi setelah lewat pendorong. Jauhkan pendorong organik dari zona sensor, perlambat sabuk, atau perkecil `ITEM_GAP_MS` |
| Pendorong mendorong terlalu cepat / terlambat | `BELT_SPEED_MM_S` atau jarak pendorong salah. Ukur ulang (bagian 6) |
| `pendorong ... terlambat, item terlewat` | Dua item terlalu dekat. Beri jarak lebih dari satu siklus termasuk jeda |
| Pendorong makin lama berhenti makin jauh dari posisi awal | Periksa tegangan dan kalibrasi ulang `SERVO_*_PUSH_MS` serta `SERVO_*_RETURN_MS` (bagian 6) |
| ESP32 restart saat servo bergerak (`Brownout detector was triggered`) | Servo masih mengambil daya dari jalur ESP32. Pakai LM2596 kedua (5 V) terpisah dan kapasitor 1000 µF |

**Koneksi Firebase.** Gunakan Arduino-ESP32 3.3.12 dengan bundel CA bawaan.
Firmware mencoba NTP. Jika waktu belum tersedia, firmware memakai waktu
kompilasi sebagai acuan awal untuk mengambil header Date melalui HTTPS
tanpa kredensial dari www.google.com/generate_204. Login Firebase menunggu
sinkronisasi dan memakai koneksi TLS tersendiri. Jika keduanya gagal, periksa
akses internet, DNS, NTP dan tanggal kompilasi firmware.
