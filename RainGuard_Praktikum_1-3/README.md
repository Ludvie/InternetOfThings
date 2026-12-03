# RainGuard - Paket Praktikum 1 sampai 3

Board: DOIT ESP32 DEVKIT V1, framework Arduino / PlatformIO.

## Isi
- `firmware/src/main.cpp`: firmware integrasi RainGuard (sensor + ADC + filter + hysteresis + PWM + OLED + FreeRTOS + JSON).
- `firmware/examples/lab01_blocking_nonblocking.cpp`: eksperimen Praktikum 1.
- `firmware/examples/lab02_greenhouse_dryrun.cpp`: eksperimen Praktikum 2 dan soal C6 modul (greenhouse; terpisah dari RainGuard).
- `firmware/examples/lab03_i2c_scanner.cpp`: I2C scanner Praktikum 3.
- `firmware/examples/lab03_deepsleep_demo.cpp`: eksperimen Deep Sleep dan RTC_DATA_ATTR Praktikum 3.
- `firmware/diagram.json`: rancangan rangkaian Wokwi gabungan.
- `firmware/platformio.ini`: dependensi PlatformIO.
- `firmware/wokwi.toml`: koneksi firmware PlatformIO ke Wokwi.

## Build
1. Buka folder `firmware` sebagai project PlatformIO.
2. Jalankan PlatformIO: Build.
3. Jalankan Wokwi Simulator dari VS Code atau impor rangkaian ke editor Wokwi.
4. Serial Monitor: 115200 baud.

## Kalibrasi wajib
Di `main.cpp`, ubah:
- `LIGHT_THRESHOLD_RAW`
- `RAIN_DRY_MV`
- `RAIN_WET_MV`

Gunakan hasil pengukuran aktual pada pelat kering/basah dan cahaya terang/gelap. Jangan menganggap angka awal sebagai nilai universal.

## Program eksperimen terpisah
File dalam `examples/` tidak ikut dikompilasi otomatis. Untuk menjalankannya, salin isi salah satu file ke `firmware/src/main.cpp`, lalu Build/Run. Setelah eksperimen, pulihkan firmware utama RainGuard.

## Catatan Deep Sleep
Deep Sleep sengaja tidak diaktifkan pada firmware utama karena RainGuard harus memantau hujan secara kontinu. Program Deep Sleep hanya untuk demonstrasi Praktikum Minggu 3.

## Keselamatan
- GPIO34/35 adalah input-only dan ADC1.
- Pastikan tegangan analog ke ESP32 tidak lebih dari batas aman 3,3 V.
- Periksa spesifikasi catu daya modul rain sensor.
- Jangan membasahi ESP32/breadboard; hanya pelat rain sensor yang boleh terkena tetesan.
- Jangan menguji beban listrik PLN/220 VAC tanpa fasilitas, isolasi, dan pengawasan laboratorium.
