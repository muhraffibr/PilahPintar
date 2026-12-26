# Akses Firebase PilahPintar

Aturan di Git baru berlaku setelah admin menerapkannya pada Realtime Database
yang dipakai alat. Build 4 memakai login. APK tanpa login akan kehilangan
akses saat aturan baru berlaku.

## Migrasi proyek aktif

1. Hentikan alat, kosongkan antrean, dan putuskan daya motor serta servo.
   Simpan salinan aturan aktif dan cadangan data secara privat. Pastikan
   proyek dan URL database sama dengan konfigurasi lokal. Jangan impor
   `seed_data.json` ke database aktif karena impor di root mengganti data.
2. Di Firebase Console buka **Realtime Database → Rules**. Bandingkan
   aturan aktif dengan [database.rules.json](database.rules.json). Untuk
   database khusus PilahPintar, terapkan aturan ini dan pilih **Publish**.
   Jika database dipakai sistem lain, gabungkan aturan per jalur dan pastikan
   tidak ada akses umum dari root. Periksa dan batalkan perintah tertunda
   lama melalui admin saat alat terisolasi.
3. Hapus izin UID perangkat lama dari `devices` dan nonaktifkan akun lama
   di **Authentication → Users**. Periksa juga entri lain di `operators`
   dan `devices`. Pertahankan hanya UID yang dikenali dan berwenang.
4. Aktifkan **Authentication → Sign-in method → Email/Password**. Buat
   akun baru khusus ESP32 dan akun terpisah untuk setiap operator. Gunakan
   sandi panjang, acak dan unik dari pengelola sandi.
5. Di **Realtime Database → Data**, tambahkan dua entri berikut sebagai
   boolean memakai UID dari **Authentication → Users**. Jangan pakai email
   sebagai kunci. Jangan beri satu UID kedua peran.
   - `operators/<UID_OPERATOR>` = `true`
   - `devices/<UID_ESP32_BARU>` = `true`
6. Simpan kredensial perangkat di `firmware/esp32/PilahPintar_ESP32/secrets.h`
   lokal saja. Salin dari `secrets.example.h` hanya untuk instalasi baru.
   Bangun dan unggah firmware baru saat alat tetap terisolasi. Pastikan
   waktu sudah sinkron dan heartbeat baru muncul. Jaga akses fisik ke
   papan, cadangan flash, log serial dan hasil kompilasi.
7. Pasang APK lokal build 4, masuk dengan akun operator, cek waktu pembaruan
   sensor lalu coba keluar. Verifikasi penolakan akses tanpa login di
   Rules Playground. Lakukan uji kendali terlebih dahulu di emulator.
   Pastikan kondisi aman dan fungsi penghentian darurat teruji sebelum
   pengujian dengan daya penggerak.

## Hak akses

- Operator membaca dasbor, mengatur ambang batas dan notifikasi, serta
  mengirim START/STOP berstatus PENDING dengan waktu server.
- ESP32 membaca pengaturan dan perintah, mengirim telemetri dan menambah
  riwayat. ESP32 hanya dapat mengonfirmasi perintah yang sama.
- Klien tidak dapat mengubah daftar izin. Untuk mencabut akses, hapus UID
  dari daftar terkait melalui admin dan nonaktifkan akun jika diperlukan.
- Jejak APK lama dapat tetap ada di riwayat publik. Jangan mengandalkan
  kerahasiaan konfigurasi klien sebagai kontrol akses.

## Uji lokal

Jalankan dari root proyek dengan Node.js 22 dan JDK 21 atau lebih baru.
Gunakan direktori alat lokal terpisah dari sumber Flutter.

```powershell
$tools = Join-Path $HOME 'fltools/pilahpintar-emulator'
npm install --prefix $tools --no-audit --no-fund --ignore-scripts @firebase/rules-unit-testing@5 firebase@12 firebase-tools@15
$env:NODE_PATH = Join-Path $tools 'node_modules'
& "$env:NODE_PATH/.bin/firebase.cmd" emulators:exec --only database --project demo-pilahpintar 'node firebase/test/rules.cjs'
```

Pengujian memakai data contoh di emulator lokal pada 127.0.0.1 port 9106.
Hasilnya tidak membuktikan aturan aktif, login HP, TLS pada papan, atau
gerakan mesin. Lihat [aturan Firebase](https://firebase.google.com/docs/database/security/rules-conditions)
dan [emulator database](https://firebase.google.com/docs/emulator-suite/connect_rtdb).
