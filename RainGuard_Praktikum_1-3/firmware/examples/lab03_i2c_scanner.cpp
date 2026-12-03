/*
  Praktikum Minggu 3 - I2C Scanner
  SDA GPIO21, SCL GPIO22. Target: BMP/BME280 0x76/0x77 dan OLED 0x3C/0x3D.
*/
#include <Arduino.h>
#include <Wire.h>

void setup() {
  Serial.begin(115200);
  Wire.begin(21, 22);
  delay(100);
  Serial.println("\n[I2C] Scanner mulai");
  uint8_t count = 0;

  for (uint8_t address = 1; address < 127; address++) {
    Wire.beginTransmission(address);
    uint8_t error = Wire.endTransmission();
    if (error == 0) {
      Serial.printf("Perangkat ditemukan pada 0x%02X\n", address);
      count++;
    }
  }

  Serial.printf("Jumlah perangkat: %u\n", count);
  Serial.println("Target umum: BMP/BME280=0x76/0x77, OLED=0x3C/0x3D");
}

void loop() {
  delay(1000);
}
