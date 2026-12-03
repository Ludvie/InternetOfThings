/*
  Praktikum Minggu 2 - eksperimen greenhouse terpisah:
  ADC1 + analogReadMilliVolts + Moving Average + hysteresis + PWM + JSON
  + Dry-Run Pump Safety Cut-Off (15 detik).
  Ini adalah eksperimen modul greenhouse, BUKAN fungsi inti RainGuard.
  Jangan menghubungkan beban 220 VAC untuk uji mahasiswa; gunakan simulator
  atau indikator beban tegangan rendah dan pengawasan laboratorium.
*/
#include <Arduino.h>
#include <DHT.h>
#include <ArduinoJson.h>
#include <math.h>

#define PIN_DHT 4
#define PIN_SOIL_ADC1 34
#define PIN_BUTTON_MODE 15
#define PIN_RELAY_PUMP 26
#define PIN_PWM_FAN 18
#define PIN_FAULT_LED 2
#define DHT_TYPE DHT22
#define USE_HYSTERESIS 1

const int MV_SOIL_DRY = 2650;
const int MV_SOIL_WET = 1100;
const float PUMP_ON_PCT = 35.0f;
const float PUMP_OFF_PCT = 60.0f;
const float SINGLE_THRESHOLD_PCT = 45.0f;

const uint8_t FILTER_N = 5;
const uint32_t READ_INTERVAL_MS = 1000;
const uint32_t DHT_INTERVAL_MS = 2000;
const uint32_t PUMP_MAX_RUN_MS = 15000;
const float SOIL_PROGRESS_MIN_PCT = 2.0f;

const int PWM_FREQ_HZ = 5000;
const int PWM_RES_BITS = 8;
const int PWM_CHANNEL = 0;

DHT dht(PIN_DHT, DHT_TYPE);
uint32_t mvBuffer[FILTER_N] = {0};
uint8_t mvIndex = 0;
uint8_t mvCount = 0;

bool pumpOn = false;
bool pumpWasOn = false;
bool manualOverride = false;
bool buttonPrevious = HIGH;
bool dryRunFault = false;
bool soilProgressSeen = false;

uint32_t pumpStartedAt = 0;
uint32_t lastReadAt = 0;
uint32_t lastDhtAt = 0;
uint32_t lastDebounceAt = 0;
uint32_t lastBlinkAt = 0;
uint32_t packetSeq = 0;
uint32_t relaySwitches = 0;

float soilPctAtPumpStart = 0.0f;
float tempC = NAN;
float humidityPct = NAN;
float soilPct = 0.0f;

void setupPwm() {
#if defined(ESP_ARDUINO_VERSION) && defined(ESP_ARDUINO_VERSION_VAL) && \
    (ESP_ARDUINO_VERSION >= ESP_ARDUINO_VERSION_VAL(3, 0, 0))
  ledcAttach(PIN_PWM_FAN, PWM_FREQ_HZ, PWM_RES_BITS);
#else
  ledcSetup(PWM_CHANNEL, PWM_FREQ_HZ, PWM_RES_BITS);
  ledcAttachPin(PIN_PWM_FAN, PWM_CHANNEL);
#endif
}

void writePwm(uint8_t duty) {
#if defined(ESP_ARDUINO_VERSION) && defined(ESP_ARDUINO_VERSION_VAL) && \
    (ESP_ARDUINO_VERSION >= ESP_ARDUINO_VERSION_VAL(3, 0, 0))
  ledcWrite(PIN_PWM_FAN, duty);
#else
  ledcWrite(PWM_CHANNEL, duty);
#endif
}

uint32_t readSoilMvFiltered() {
  const uint32_t mv = analogReadMilliVolts(PIN_SOIL_ADC1);
  mvBuffer[mvIndex] = mv;
  mvIndex = (mvIndex + 1) % FILTER_N;
  if (mvCount < FILTER_N) mvCount++;

  uint64_t total = 0;
  for (uint8_t i = 0; i < mvCount; i++) total += mvBuffer[i];
  return (uint32_t)(total / mvCount);
}

void updateDhtIfDue(uint32_t now) {
  if (lastDhtAt == 0 || now - lastDhtAt >= DHT_INTERVAL_MS) {
    lastDhtAt = now;
    const float h = dht.readHumidity();
    const float t = dht.readTemperature();
    if (!isnan(h) && !isnan(t)) {
      humidityPct = h;
      tempC = t;
    }
  }
}

void updateButton(uint32_t now) {
  const bool reading = digitalRead(PIN_BUTTON_MODE);
  if (reading == LOW && buttonPrevious == HIGH && now - lastDebounceAt > 60) {
    lastDebounceAt = now;
    manualOverride = !manualOverride;
    Serial.printf("{\"event\":\"manual_override\",\"enabled\":%s}\n",
                  manualOverride ? "true" : "false");
  }
  buttonPrevious = reading;
}

void updatePumpSafety(uint32_t now) {
  const bool previousPump = pumpOn;

  if (dryRunFault) {
    pumpOn = false;
  } else if (manualOverride) {
    pumpOn = true;
  } else {
#if USE_HYSTERESIS
    if (soilPct < PUMP_ON_PCT) pumpOn = true;
    else if (soilPct >= PUMP_OFF_PCT) pumpOn = false;
#else
    pumpOn = (soilPct < SINGLE_THRESHOLD_PCT);
#endif
  }

  if (pumpOn && !pumpWasOn) {
    pumpStartedAt = now;
    soilPctAtPumpStart = soilPct;
    soilProgressSeen = false;
  }

  if (pumpOn && soilPct >= soilPctAtPumpStart + SOIL_PROGRESS_MIN_PCT) {
    soilProgressSeen = true;
  }

  if (pumpOn && !soilProgressSeen && now - pumpStartedAt >= PUMP_MAX_RUN_MS) {
    dryRunFault = true;
    pumpOn = false;
    Serial.println("{\"event\":\"fault\",\"fault\":\"DRY_RUN_PROTECTION\"}");
  }

  if (pumpOn != previousPump) relaySwitches++;
  digitalWrite(PIN_RELAY_PUMP, pumpOn ? HIGH : LOW); // sesuaikan jika relay active-low
  pumpWasOn = pumpOn;
}

void printTelemetry(uint32_t adcRaw, uint32_t soilMv, uint8_t pwmDuty) {
  JsonDocument doc;
  doc["device_id"] = "lab02-greenhouse-demo";
  doc["seq"] = ++packetSeq;
  doc["adc_raw"] = adcRaw;
  doc["soil_mv_avg"] = soilMv;
  doc["soil_pct"] = soilPct;
  if (!isnan(tempC)) doc["temp_c"] = tempC;
  else doc["temp_c"] = nullptr;
  if (!isnan(humidityPct)) doc["air_hum_pct"] = humidityPct;
  else doc["air_hum_pct"] = nullptr;
  doc["pump_on"] = pumpOn;
  doc["relay_switches"] = relaySwitches;
  doc["fan_pwm_pct"] = (pwmDuty * 100.0f) / 255.0f;
  doc["ctrl_mode"] = manualOverride ? "MANUAL" : (USE_HYSTERESIS ? "HYSTERESIS" : "SINGLE_THR");
  doc["fault"] = dryRunFault ? "DRY_RUN_PROTECTION" : "NONE";
  serializeJson(doc, Serial);
  Serial.println();
}

void setup() {
  Serial.begin(115200);
  pinMode(PIN_SOIL_ADC1, INPUT); // GPIO34 input-only; jangan INPUT_PULLUP
  pinMode(PIN_BUTTON_MODE, INPUT_PULLUP);
  pinMode(PIN_RELAY_PUMP, OUTPUT);
  pinMode(PIN_FAULT_LED, OUTPUT);
  digitalWrite(PIN_RELAY_PUMP, LOW);
  digitalWrite(PIN_FAULT_LED, LOW);
  analogReadResolution(12);
  analogSetPinAttenuation(PIN_SOIL_ADC1, ADC_11db);
  setupPwm();
  dht.begin();
  Serial.println("{\"event\":\"boot\",\"lab\":\"Minggu 2\"}");
}

void loop() {
  const uint32_t now = millis();
  updateButton(now);
  updateDhtIfDue(now);

  if (now - lastReadAt >= READ_INTERVAL_MS) {
    lastReadAt = now;
    const uint32_t adcRaw = analogRead(PIN_SOIL_ADC1);
    const uint32_t soilMv = readSoilMvFiltered();
    soilPct = (float)(MV_SOIL_DRY - (int)soilMv) * 100.0f /
              (float)(MV_SOIL_DRY - MV_SOIL_WET);
    soilPct = constrain(soilPct, 0.0f, 100.0f);

    updatePumpSafety(now);

    int duty = 0;
    if (!isnan(tempC)) {
      duty = map((long)(tempC * 10.0f), 280, 380, 0, 255);
      duty = constrain(duty, 0, 255);
    }
    writePwm((uint8_t)duty);
    printTelemetry(adcRaw, soilMv, (uint8_t)duty);
  }

  if (dryRunFault && now - lastBlinkAt >= 250) {
    lastBlinkAt = now;
    digitalWrite(PIN_FAULT_LED, !digitalRead(PIN_FAULT_LED));
  }
  delay(1);
}
