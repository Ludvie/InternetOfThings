/*
  RAINGUARD - firmware integrasi Praktikum 1-3
  Board       : DOIT ESP32 DEVKIT V1
  Sensor      : LDR (GPIO34), Rain analog (GPIO35), DHT22 (GPIO4)
  I2C         : BMP280 (0x76) + OLED SSD1306 (0x3C), SDA=21 SCL=22
  Output      : LED hujan GPIO26, buzzer GPIO27, LED PWM demo GPIO18

  Catatan:
  - Rain sensor di Wokwi diemulasikan dengan potentiometer pada GPIO35.
  - Nilai kalibrasi di bawah hanya nilai awal; ukur ulang pada perangkat fisik.
  - Firmware utama TIDAK menggunakan Deep Sleep agar monitoring hujan kontinu.
  - Deep Sleep tersedia sebagai program eksperimen terpisah di examples/.
*/

#include <Arduino.h>
#include <Wire.h>
#include <DHT.h>
#include <ArduinoJson.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <Adafruit_BMP280.h>
#include <math.h>

// ---------------- PIN ----------------
static const int PIN_LDR       = 34; // ADC1, input-only
static const int PIN_RAIN      = 35; // ADC1, input-only
static const int PIN_DHT       = 4;
static const int PIN_LED_RAIN  = 26;
static const int PIN_BUZZER    = 27;
static const int PIN_PWM_DEMO  = 18;
static const int I2C_SDA       = 21;
static const int I2C_SCL       = 22;
static const int BUZZER_FREQ_HZ = 2000;

// ---------------- SENSOR / DISPLAY ----------------
static const uint8_t DHT_TYPE = DHT22;
static const uint8_t OLED_ADDR = 0x3C;
static const uint8_t BMP_ADDR  = 0x76;
static const int OLED_WIDTH = 128;
static const int OLED_HEIGHT = 64;

DHT dht(PIN_DHT, DHT_TYPE);
Adafruit_SSD1306 display(OLED_WIDTH, OLED_HEIGHT, &Wire, -1);
Adafruit_BMP280 bmp;
bool oledReady = false;
bool bmpReady = false;

// ---------------- KALIBRASI ----------------
// Kalibrasikan dari Serial Monitor di lokasi pemasangan.
// Asumsi awal LDR: ADC lebih tinggi = lebih terang.
static const int LIGHT_THRESHOLD_RAW = 2000;

// Isi dengan hasil ukur aktual:
// RAIN_DRY_MV = tegangan sensor saat pelat kering.
// RAIN_WET_MV = tegangan sensor saat pelat basah.
// Formula di bawah tetap dapat dipakai bila arah sensor terbalik,
// selama kedua nilai hasil kalibrasi tidak sama.
static const int RAIN_DRY_MV = 2600;
static const int RAIN_WET_MV = 1100;

// Hysteresis pada indeks kebasahan hasil kalibrasi (0-100%).
// Status HUJAN masuk pada >=70%, kembali KERING pada <=40%.
static const float RAIN_ON_WET_PCT  = 70.0f;
static const float RAIN_OFF_WET_PCT = 40.0f;

static const uint8_t FILTER_N = 5;
static const uint32_t SENSOR_INTERVAL_MS = 1000;
static const uint32_t DHT_INTERVAL_MS = 2000;
static const uint32_t BMP_INTERVAL_MS = 5000;

// PWM demo Praktikum 2: suhu 28 C -> 0%, suhu 38 C -> 100%.
static const int PWM_FREQ_HZ = 5000;
static const int PWM_RES_BITS = 8;
static const int PWM_CHANNEL = 0;

DHT* unusedDhtPointer = nullptr;

// ---------------- DATA ANTAR-TASK ----------------
struct SensorSnapshot {
  uint32_t seq = 0;
  int ldrRaw = 0;
  uint32_t ldrMv = 0;
  int rainRaw = 0;
  uint32_t rainMv = 0;
  float rainWetPct = 0.0f;
  bool bright = false;
  bool rainDetected = false;
  bool rainChanged = false;

  bool dhtValid = false;
  float dhtTempC = NAN;
  float dhtHumPct = NAN;

  bool bmpValid = false;
  float bmpTempC = NAN;
  float pressureHpa = NAN;
  float altitudeM = NAN;

  uint8_t pwmDuty = 0;
};

SensorSnapshot sharedData;
SemaphoreHandle_t dataMutex = nullptr;
SemaphoreHandle_t i2cMutex = nullptr;
bool rainDetectedState = false;
uint32_t packetSequence = 0;

// ---------------- UTILITAS ADC ----------------
int readAverageRaw(int pin) {
  uint32_t total = 0;
  for (uint8_t i = 0; i < FILTER_N; i++) {
    total += analogRead(pin);
    vTaskDelay(pdMS_TO_TICKS(3));
  }
  return (int)(total / FILTER_N);
}

uint32_t readAverageMilliVolts(int pin) {
  uint64_t total = 0;
  for (uint8_t i = 0; i < FILTER_N; i++) {
    total += analogReadMilliVolts(pin);
    vTaskDelay(pdMS_TO_TICKS(3));
  }
  return (uint32_t)(total / FILTER_N);
}

float calculateWetPercent(uint32_t rainMv) {
  const float denominator = (float)(RAIN_DRY_MV - RAIN_WET_MV);
  if (fabsf(denominator) < 1.0f) return 0.0f;
  float value = ((float)RAIN_DRY_MV - (float)rainMv) * 100.0f / denominator;
  return constrain(value, 0.0f, 100.0f);
}

// ---------------- PWM LEDC (CORE ESP32 v2.x / v3.x) ----------------
void setupPwmDemo() {
#if defined(ESP_ARDUINO_VERSION) && defined(ESP_ARDUINO_VERSION_VAL) && \
    (ESP_ARDUINO_VERSION >= ESP_ARDUINO_VERSION_VAL(3, 0, 0))
  ledcAttach(PIN_PWM_DEMO, PWM_FREQ_HZ, PWM_RES_BITS);
#else
  ledcSetup(PWM_CHANNEL, PWM_FREQ_HZ, PWM_RES_BITS);
  ledcAttachPin(PIN_PWM_DEMO, PWM_CHANNEL);
#endif
}

void writePwmDemo(uint8_t duty) {
#if defined(ESP_ARDUINO_VERSION) && defined(ESP_ARDUINO_VERSION_VAL) && \
    (ESP_ARDUINO_VERSION >= ESP_ARDUINO_VERSION_VAL(3, 0, 0))
  ledcWrite(PIN_PWM_DEMO, duty);
#else
  ledcWrite(PWM_CHANNEL, duty);
#endif
}

uint8_t temperatureToPwm(float temperatureC) {
  long duty = map((long)(temperatureC * 10.0f), 280, 380, 0, 255);
  duty = constrain(duty, 0L, 255L);
  return (uint8_t)duty;
}

// ---------------- I2C SCANNER ----------------
void scanI2C() {
  Serial.println("[I2C] Memulai pemindaian bus...");
  uint8_t found = 0;
  for (uint8_t address = 1; address < 127; address++) {
    Wire.beginTransmission(address);
    uint8_t error = Wire.endTransmission();
    if (error == 0) {
      Serial.printf("[I2C] Perangkat ditemukan: 0x%02X\n", address);
      found++;
    }
  }
  if (found == 0) Serial.println("[I2C] Tidak ada perangkat terdeteksi.");
  Serial.printf("[I2C] Total perangkat: %u\n", found);
}

// ---------------- TASK SENSOR (CORE 1) ----------------
void TaskSensor(void* parameter) {
  uint32_t lastDhtRead = 0;
  uint32_t lastBmpRead = 0;
  TickType_t lastWake = xTaskGetTickCount();

  for (;;) {
    const uint32_t now = millis();
    SensorSnapshot next;

    // Ambil snapshot sebelumnya agar nilai sensor lambat dapat dipertahankan.
    if (xSemaphoreTake(dataMutex, portMAX_DELAY) == pdTRUE) {
      next = sharedData;
      xSemaphoreGive(dataMutex);
    }

    next.ldrRaw = readAverageRaw(PIN_LDR);
    next.ldrMv = readAverageMilliVolts(PIN_LDR);
    next.rainRaw = readAverageRaw(PIN_RAIN);
    next.rainMv = readAverageMilliVolts(PIN_RAIN);
    next.rainWetPct = calculateWetPercent(next.rainMv);
    next.bright = (next.ldrRaw >= LIGHT_THRESHOLD_RAW);

    const bool previousRainState = rainDetectedState;
    if (!rainDetectedState && next.rainWetPct >= RAIN_ON_WET_PCT) {
      rainDetectedState = true;
    } else if (rainDetectedState && next.rainWetPct <= RAIN_OFF_WET_PCT) {
      rainDetectedState = false;
    }
    next.rainDetected = rainDetectedState;
    next.rainChanged = (previousRainState != rainDetectedState);

    // DHT22 dibaca minimal setiap 2 detik.
    if (lastDhtRead == 0 || now - lastDhtRead >= DHT_INTERVAL_MS) {
      lastDhtRead = now;
      const float t = dht.readTemperature();
      const float h = dht.readHumidity();
      next.dhtValid = !(isnan(t) || isnan(h));
      if (next.dhtValid) {
        next.dhtTempC = t;
        next.dhtHumPct = h;
        next.pwmDuty = temperatureToPwm(t);
      } else {
        next.pwmDuty = 0;
      }
    }

    // BMP280 dan OLED berbagi bus I2C; akses bus dilindungi mutex.
    if (bmpReady && (lastBmpRead == 0 || now - lastBmpRead >= BMP_INTERVAL_MS)) {
      lastBmpRead = now;
      if (xSemaphoreTake(i2cMutex, pdMS_TO_TICKS(250)) == pdTRUE) {
        next.bmpTempC = bmp.readTemperature();
        next.pressureHpa = bmp.readPressure() / 100.0f;
        next.altitudeM = bmp.readAltitude(1013.25f);
        next.bmpValid = !isnan(next.bmpTempC) && !isnan(next.pressureHpa);
        xSemaphoreGive(i2cMutex);
      }
    }

    next.seq = ++packetSequence;

    digitalWrite(PIN_LED_RAIN, next.rainDetected ? HIGH : LOW);
    if (next.rainDetected) {
      tone(PIN_BUZZER, BUZZER_FREQ_HZ);
    } else {
      noTone(PIN_BUZZER);
    }
    writePwmDemo(next.pwmDuty);

    if (xSemaphoreTake(dataMutex, portMAX_DELAY) == pdTRUE) {
      sharedData = next;
      xSemaphoreGive(dataMutex);
    }

    vTaskDelayUntil(&lastWake, pdMS_TO_TICKS(SENSOR_INTERVAL_MS));
  }
}

// ---------------- TASK DISPLAY + JSON (CORE 0) ----------------
void drawOled(const SensorSnapshot& s) {
  if (!oledReady) return;

  display.clearDisplay();
  display.setTextSize(1);
  display.setTextColor(SSD1306_WHITE);

  display.setCursor(0, 0);
  display.println("RAINGUARD MONITOR");

  display.setCursor(0, 10);
  display.print("RAIN: ");
  display.println(s.rainDetected ? "HUJAN" : "KERING");

  display.setCursor(0, 20);
  display.print("LIGHT: ");
  display.println(s.bright ? "TERANG" : "GELAP/REDUP");

  display.setCursor(0, 30);
  display.printf("LDR:%d RAIN:%d", s.ldrRaw, s.rainRaw);

  display.setCursor(0, 40);
  if (s.dhtValid) display.printf("DHT:%.1fC %.0f%%", s.dhtTempC, s.dhtHumPct);
  else display.print("DHT: tidak tersedia");

  display.setCursor(0, 50);
  if (s.bmpValid) display.printf("P:%.0fhPa T:%.1fC", s.pressureHpa, s.bmpTempC);
  else display.print("BMP280: tidak tersedia");

  display.display();
}

void printJson(const SensorSnapshot& s) {
  JsonDocument doc;
  doc["device_id"] = "rainguard-esp32-01";
  doc["seq"] = s.seq;
  doc["ldr_raw"] = s.ldrRaw;
  doc["ldr_mv"] = s.ldrMv;
  doc["rain_raw"] = s.rainRaw;
  doc["rain_mv"] = s.rainMv;
  doc["rain_wet_pct"] = s.rainWetPct;
  doc["light_status"] = s.bright ? "TERANG" : "GELAP/REDUP";
  doc["rain_status"] = s.rainDetected ? "HUJAN" : "KERING";
  doc["led_alarm"] = s.rainDetected;
  doc["buzzer_alarm"] = s.rainDetected;

  if (s.dhtValid) {
    doc["dht_temp_c"] = s.dhtTempC;
    doc["dht_hum_pct"] = s.dhtHumPct;
  } else {
    doc["dht_temp_c"] = nullptr;
    doc["dht_hum_pct"] = nullptr;
  }

  if (s.bmpValid) {
    doc["bmp_temp_c"] = s.bmpTempC;
    doc["pressure_hpa"] = s.pressureHpa;
    doc["altitude_m"] = s.altitudeM;
  } else {
    doc["bmp_temp_c"] = nullptr;
    doc["pressure_hpa"] = nullptr;
    doc["altitude_m"] = nullptr;
  }

  doc["pwm_duty"] = s.pwmDuty;
  doc["pwm_pct"] = (s.pwmDuty * 100.0f) / 255.0f;
  if (s.rainChanged) {
    doc["event"] = s.rainDetected ? "RAIN_START" : "RAIN_STOP";
  }

  serializeJson(doc, Serial);
  Serial.println();
}

void TaskDisplay(void* parameter) {
  for (;;) {
    SensorSnapshot local;
    if (xSemaphoreTake(dataMutex, portMAX_DELAY) == pdTRUE) {
      local = sharedData;
      xSemaphoreGive(dataMutex);
    }

    if (xSemaphoreTake(i2cMutex, pdMS_TO_TICKS(250)) == pdTRUE) {
      drawOled(local);
      xSemaphoreGive(i2cMutex);
    }

    printJson(local);
    vTaskDelay(pdMS_TO_TICKS(1000));
  }
}

// ---------------- SETUP / LOOP ----------------
void setup() {
  Serial.begin(115200);
  delay(200);

  pinMode(PIN_LDR, INPUT);
  pinMode(PIN_RAIN, INPUT);
  pinMode(PIN_LED_RAIN, OUTPUT);
  pinMode(PIN_BUZZER, OUTPUT);
  digitalWrite(PIN_LED_RAIN, LOW);
  noTone(PIN_BUZZER);
  digitalWrite(PIN_BUZZER, LOW);

  analogReadResolution(12);
  analogSetPinAttenuation(PIN_LDR, ADC_11db);
  analogSetPinAttenuation(PIN_RAIN, ADC_11db);

  setupPwmDemo();
  writePwmDemo(0);
  dht.begin();

  dataMutex = xSemaphoreCreateMutex();
  i2cMutex = xSemaphoreCreateMutex();

  Wire.begin(I2C_SDA, I2C_SCL);
  scanI2C();

  oledReady = display.begin(SSD1306_SWITCHCAPVCC, OLED_ADDR);
  if (!oledReady) Serial.println("[OLED] Tidak terdeteksi pada alamat 0x3C.");

  bmpReady = bmp.begin(BMP_ADDR);
  if (!bmpReady) Serial.println("[BMP280] Tidak terdeteksi pada alamat 0x76. Lanjut tanpa BMP280.");

  Serial.println("{\"event\":\"boot\",\"device_id\":\"rainguard-esp32-01\"}");
  Serial.println("[INFO] Monitoring kontinu aktif. Deep Sleep tidak diaktifkan pada firmware utama.");

  xTaskCreatePinnedToCore(TaskSensor, "TaskSensor", 4096, nullptr, 2, nullptr, 1);
  xTaskCreatePinnedToCore(TaskDisplay, "TaskDisplay", 4096, nullptr, 1, nullptr, 0);
}

void loop() {
  vTaskDelay(pdMS_TO_TICKS(1000));
}
