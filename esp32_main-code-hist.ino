#include <WiFi.h>
#include <FirebaseESP32.h>
#include <DHT.h>
#include <Wire.h>
#include <LiquidCrystal_I2C.h>
#include "time.h" 

// --- Credentials ---
#define WIFI_SSID "IOT"
#define WIFI_PASSWORD "12345678"
#define DATABASE_URL "https://agri-monitoring-334aa-default-rtdb.asia-southeast1.firebasedatabase.app"
#define DATABASE_SECRET "6nRbYgBHT9crtok8nkuIrkvlenUoZW17Nd8BAMgk"

// --- NTP Settings ---
const char* ntpServer = "pool.ntp.org";
const long  gmtOffset_sec = 19800; // GMT+5:30 (India)
const int   daylightOffset_sec = 0;

// --- Pins ---
#define DHTPIN 4
#define DHTTYPE DHT11
#define SOIL1_PIN 34
#define SOIL2_PIN 35
#define RELAY1_PIN 18
#define RELAY2_PIN 19

// --- User Logic Settings ---
const int DRY_VAL = 3500; 
const int WET_VAL = 1500; 
const int THRESHOLD = 2600; 
const float alpha = 0.8; // User Correction: Fast response filter

DHT dht(DHTPIN, DHTTYPE);
LiquidCrystal_I2C lcd(0x27, 16, 2); 
FirebaseData fbdo;
FirebaseAuth auth;
FirebaseConfig config;

float s1_f = 3500, s2_f = 3500;
unsigned long lastSync = 0, lastHistory = 0;
const unsigned long logInterval = 120000; // 2-Minute Logging

String getClock() {
  struct tm timeinfo;
  if(!getLocalTime(&timeinfo)) return "00:00:00";
  char buff[10];
  strftime(buff, sizeof(buff), "%H:%M:%S", &timeinfo);
  return String(buff);
}

void logToHistory(float t, float h, int s1, int s2, bool p1, bool p2, String m) {
  FirebaseJson hist;
  hist.set("temp", (int)t);
  hist.set("humi", (int)h);
  hist.set("s1", s1);
  hist.set("s2", s2);
  hist.set("p1", p1 ? "ON" : "OFF");
  hist.set("p2", p2 ? "ON" : "OFF");
  hist.set("mode", m);
  hist.set("time", getClock()); // Fixes Web Invalid Date
  Firebase.pushJSON(fbdo, "/history", hist);
}

void setup() {
  Serial.begin(115200);
  lcd.init(); lcd.backlight();
  lcd.print("IoT Agri..."); // Branding

  pinMode(RELAY1_PIN, OUTPUT); pinMode(RELAY2_PIN, OUTPUT);
  digitalWrite(RELAY1_PIN, HIGH); digitalWrite(RELAY2_PIN, HIGH);

  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  while (WiFi.status() != WL_CONNECTED) { delay(500); }

  configTime(gmtOffset_sec, daylightOffset_sec, ntpServer);
  config.database_url = DATABASE_URL;
  config.signer.tokens.legacy_token = DATABASE_SECRET;
  config.timeout.serverResponse = 1000; // Fixes control lag

  Firebase.begin(&config, &auth);
  Firebase.reconnectWiFi(true);
  dht.begin();
  
  logToHistory(0, 0, 0, 0, false, false, "BOOTUP");
  lcd.clear();
}

void loop() {
  // 1. Filtered Readings
  s1_f = (alpha * analogRead(SOIL1_PIN)) + (1.0 - alpha) * s1_f;
  s2_f = (alpha * analogRead(SOIL2_PIN)) + (1.0 - alpha) * s2_f;
  int p1p = constrain(map((int)s1_f, DRY_VAL, WET_VAL, 0, 100), 0, 100);
  int p2p = constrain(map((int)s2_f, DRY_VAL, WET_VAL, 0, 100), 0, 100);
  float h = dht.readHumidity();
  float t = dht.readTemperature();

  // 2. Control Logic (Manual Fix)
  String mode = "auto";
  bool mP1 = false, mP2 = false;
  Firebase.getString(fbdo, "/control/mode"); mode = fbdo.stringData();
  Firebase.getBool(fbdo, "/control/p1_manual"); mP1 = fbdo.boolData();
  Firebase.getBool(fbdo, "/control/p2_manual"); mP2 = fbdo.boolData();

  bool p1_st = (mode == "auto") ? (s1_f > THRESHOLD) : mP1;
  bool p2_st = (mode == "auto") ? (s2_f > THRESHOLD) : mP2;

  digitalWrite(RELAY1_PIN, p1_st ? LOW : HIGH); // Active Low Relays
  digitalWrite(RELAY2_PIN, p2_st ? LOW : HIGH);

  // 3. LCD & Live Sync
  lcd.setCursor(0,0); lcd.printf("T:%dC H:%d%%       %s", (int)t, (int)h, getClock().substring(0,5).c_str());
  lcd.setCursor(0,1); lcd.printf("S1:%d%% S2:%d%%   ", p1p, p2p);

  if (millis() - lastSync > 2000) {
    FirebaseJson live;
    live.set("temp", t); live.set("humi", h);
    live.set("s1", p1p); live.set("s2", p2p);
    live.set("p1_status", p1_st); live.set("p2_status", p2_st);
    Firebase.updateNode(fbdo, "/live", live);
    lastSync = millis();
  }

  if (millis() - lastHistory > logInterval) {
    logToHistory(t, h, p1p, p2p, p1_st, p2_st, mode);
    lastHistory = millis();
  }
}