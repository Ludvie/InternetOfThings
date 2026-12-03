/*
  Praktikum Minggu 1: Blocking vs Non-Blocking + JSON + toggle interval
  DHT22 GPIO4, LED GPIO2, pushbutton GPIO15 (INPUT_PULLUP).
  MODE_NON_BLOCKING=0 untuk demonstrasi delay; =1 untuk millis.
*/
#include <Arduino.h>
#include <DHT.h>
#include <ArduinoJson.h>
#include <math.h>

#define PIN_DHT 4
#define PIN_LED_ALERT 2
#define PIN_BUTTON 15
#define DHT_TYPE DHT22
#define MODE_NON_BLOCKING 1

DHT dht(PIN_DHT, DHT_TYPE);

const uint32_t INTERVAL_NORMAL_MS = 2000;
const uint32_t INTERVAL_FAST_MS = 500;
const uint32_t DHT_READ_INTERVAL_MS = 2000;
const float TEMP_ALERT_C = 32.0f;

bool fastMode = false;
bool buttonPrevious = HIGH;
bool alertLed = false;
uint32_t telemetryIntervalMs = INTERVAL_NORMAL_MS;
uint32_t lastTelemetryMs = 0;
uint32_t lastDhtReadMs = 0;
uint32_t lastButtonMs = 0;
uint32_t packetSeq = 0;
float cachedTemp = NAN;
float cachedHumidity = NAN;

void pollButton() {
  const bool current = digitalRead(PIN_BUTTON);
  const uint32_t now = millis();

  if (current == LOW && buttonPrevious == HIGH && now - lastButtonMs > 50) {
    lastButtonMs = now;
    fastMode = !fastMode;
    telemetryIntervalMs = fastMode ? INTERVAL_FAST_MS : INTERVAL_NORMAL_MS;
    lastTelemetryMs = now;
    Serial.printf("{\"event\":\"mode_change\",\"mode\":\"%s\",\"interval_ms\":%lu}\n",
                  fastMode ? "FAST" : "NORMAL",
                  (unsigned long)telemetryIntervalMs);
  }
  buttonPrevious = current;
}

void readDhtIfDue() {
  const uint32_t now = millis();
  if (lastDhtReadMs == 0 || now - lastDhtReadMs >= DHT_READ_INTERVAL_MS) {
    lastDhtReadMs = now;
    const float h = dht.readHumidity();
    const float t = dht.readTemperature();
    if (!isnan(h) && !isnan(t)) {
      cachedTemp = t;
      cachedHumidity = h;
      alertLed = (t >= TEMP_ALERT_C);
      digitalWrite(PIN_LED_ALERT, alertLed ? HIGH : LOW);
    }
  }
}

void sendTelemetry() {
  JsonDocument doc;
  doc["device_id"] = "esp32-unib-node01";
  doc["seq"] = ++packetSeq;
  doc["uptime_ms"] = millis();
  doc["mode"] = fastMode ? "fast-500ms" : "normal-2000ms";

  if (!isnan(cachedTemp) && !isnan(cachedHumidity)) {
    doc["temp_c"] = serialized(String(cachedTemp, 2));
    doc["hum_pct"] = serialized(String(cachedHumidity, 2));
    doc["alert"] = alertLed;
  } else {
    doc["sensor_valid"] = false;
  }

  serializeJson(doc, Serial);
  Serial.println();
}

void setup() {
  Serial.begin(115200);
  pinMode(PIN_LED_ALERT, OUTPUT);
  pinMode(PIN_BUTTON, INPUT_PULLUP);
  digitalWrite(PIN_LED_ALERT, LOW);
  dht.begin();
  Serial.println("{\"event\":\"boot\",\"msg\":\"Praktikum 1 ready\"}");
}

void loop() {
#if MODE_NON_BLOCKING == 0
  pollButton();
  delay(telemetryIntervalMs); // sengaja blocking untuk eksperimen pembanding
  readDhtIfDue();
  sendTelemetry();
#else
  pollButton();
  readDhtIfDue();
  const uint32_t now = millis();
  if (now - lastTelemetryMs >= telemetryIntervalMs) {
    lastTelemetryMs = now;
    sendTelemetry();
  }
  delay(1); // memberi waktu scheduler; bukan jeda kerja utama
#endif
}
