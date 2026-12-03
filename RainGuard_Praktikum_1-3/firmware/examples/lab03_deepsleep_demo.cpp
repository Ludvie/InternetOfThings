/*
  Praktikum Minggu 3 - Deep Sleep standalone demo.
  ESP32 DevKit V1 + BMP280 (0x76) + OLED SSD1306 (0x3C)
  Timer wakeup 10 detik + EXT0 GPIO15 aktif LOW.
  Uji file ini secara TERPISAH, bukan firmware utama RainGuard.
*/
#include <Arduino.h>
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <Adafruit_BMP280.h>
#include "esp_sleep.h"

#define OLED_ADDR 0x3C
#define BMP_ADDR 0x76
#define PIN_LED_STATUS 2
#define PIN_WAKEUP GPIO_NUM_15
#define SLEEP_SECONDS 10

Adafruit_SSD1306 display(128, 64, &Wire, -1);
Adafruit_BMP280 bmp;

RTC_DATA_ATTR uint32_t bootCount = 0;
RTC_DATA_ATTR float suhuMaks = -100.0f;
RTC_DATA_ATTR float suhuMin = 100.0f;
RTC_DATA_ATTR float suhuTerakhir = NAN;

void printWakeCause() {
  const esp_sleep_wakeup_cause_t cause = esp_sleep_get_wakeup_cause();
  Serial.printf("\n[RTC] Boot ke-%lu\n", (unsigned long)bootCount);

  if (cause == ESP_SLEEP_WAKEUP_TIMER) {
    Serial.println("[RTC] Wakeup: TIMER");
  } else if (cause == ESP_SLEEP_WAKEUP_EXT0) {
    Serial.println("[RTC] Wakeup: EXT0 GPIO15");
  } else {
    Serial.println("[RTC] Wakeup: Power-on/reset");
  }
}

void setup() {
  Serial.begin(115200);
  pinMode(PIN_LED_STATUS, OUTPUT);
  pinMode((int)PIN_WAKEUP, INPUT_PULLUP);
  digitalWrite(PIN_LED_STATUS, HIGH);
  bootCount++;
  printWakeCause();

  Wire.begin(21, 22);
  const bool oledOk = display.begin(SSD1306_SWITCHCAPVCC, OLED_ADDR);
  const bool bmpOk = bmp.begin(BMP_ADDR);

  if (bmpOk) {
    const float t = bmp.readTemperature();
    if (!isnan(t)) {
      suhuTerakhir = t;
      if (t > suhuMaks) suhuMaks = t;
      if (t < suhuMin) suhuMin = t;
    }
  } else {
    Serial.println("[BMP280] Sensor tidak ditemukan.");
  }

  Serial.printf("[RTC] Suhu terakhir=%.2f C | Maks=%.2f C | Min=%.2f C\n",
                suhuTerakhir, suhuMaks, suhuMin);

  if (oledOk) {
    display.clearDisplay();
    display.setTextSize(1);
    display.setTextColor(SSD1306_WHITE);
    display.setCursor(0, 0);
    display.println("RAINGUARD LAB 3");
    display.setCursor(0, 12);
    display.printf("Boot: %lu", (unsigned long)bootCount);
    display.setCursor(0, 24);
    display.printf("Now : %.1f C", suhuTerakhir);
    display.setCursor(0, 36);
    display.printf("Max : %.1f C", suhuMaks);
    display.setCursor(0, 48);
    display.printf("Min : %.1f C", suhuMin);
    display.display();
    delay(500);
    display.ssd1306_command(SSD1306_DISPLAYOFF);
  }

  esp_sleep_enable_timer_wakeup((uint64_t)SLEEP_SECONDS * 1000000ULL);
  esp_sleep_enable_ext0_wakeup(PIN_WAKEUP, 0); // tombol ke GND = LOW

  digitalWrite(PIN_LED_STATUS, LOW);
  Serial.printf("[POWER] Deep Sleep %d detik...\n", SLEEP_SECONDS);
  Serial.flush();
  esp_deep_sleep_start();
}

void loop() {
  // Tidak digunakan: setiap wakeup dari deep sleep akan reboot ke setup().
}
