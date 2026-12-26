/*
 * Pembacaan kapasitas 4 tempat sampah dengan sensor ultrasonik.
 * update() mengirim satu pulsa per giliran, tiga pulsa per sensor.
 * Minimal 2 sampel sah. Perubahan kecil diratakan, perubahan
 * >= BIN_JUMP_PCT langsung dipakai.
 */
#pragma once

#include <Arduino.h>

namespace BinSensors {

constexpr uint8_t kCount = 4;

void begin();
void update();

// Kunci kategori, sama dengan aplikasi & database: organik, recyclable, logam, anorganik.
const char *key(uint8_t i);

// 0–100 %, NAN bila pengukuran terakhir gagal atau belum tersedia.
float percent(uint8_t i);

// Jarak terakhir (cm) untuk kalibrasi lewat Serial Monitor; -1 jika gagal.
float lastDistanceCm(uint8_t i);

}  // namespace BinSensors
