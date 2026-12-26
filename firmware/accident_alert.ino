// Accident alert + drowsiness warning (ESP32)
// Reference version written from the project report; not the original tested build.
// Library needed: TinyGPSPlus
#include <Wire.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <LittleFS.h>
#include <TinyGPSPlus.h>
#include <time.h>
#include "secrets.h"

// Pins: CHANGE these to match your wiring
const int PIN_SDA = 21, PIN_SCL = 22;
const int PIN_GPS_RX = 16, PIN_GPS_TX = 17;
const int PIN_BUZZER = 25;
const int PIN_RED = 26, PIN_YELLOW = 27, PIN_GREEN = 14;
const int PIN_CANCEL = 32, PIN_SOS = 33;

const float SPIKE_G = 3.5;
const float MIN_SPEED_KMPH = 20;
const bool TEST_MODE = false;   // true = skip speed check for indoor demos
const unsigned long COUNTDOWN_MS = 5000;
const unsigned long WARN_WINDOW_MS = 600000;  // 10 minutes
const int MPU = 0x68;

TinyGPSPlus gps;
HardwareSerial gpsSerial(2);
bool counting = false, sosWasDown = false;
unsigned long countStart = 0, lastSample = 0, buzzUntil = 0;
unsigned long warnTimes[3];
int warnCount = 0;
String serialLine;

void mpuWrite(byte reg, byte val) {
  Wire.beginTransmission(MPU);
  Wire.write(reg);
  Wire.write(val);
  Wire.endTransmission();
}

float readAccelG() {
  Wire.beginTransmission(MPU);
  Wire.write(0x3B);
  Wire.endTransmission(false);
  if (Wire.requestFrom(MPU, 6) != 6) return 0;
  float sum = 0;
  for (int i = 0; i < 3; i++) {
    int hi = Wire.read();
    int lo = Wire.read();
    float g = (int16_t)((hi << 8) | lo) / 2048.0;  // +-16 g range
    sum += g * g;
  }
  return sqrt(sum);
}

// PLACEHOLDER, not machine learning.
// Replace with your trained Random Forest (11 motion features).
bool isCrash(float peakG) {
  return peakG > SPIKE_G;
}

String urlEncode(const String &s) {
  String out;
  char buf[4];
  for (unsigned int i = 0; i < s.length(); i++) {
    char c = s[i];
    if (isalnum((unsigned char)c)) out += c;
    else {
      snprintf(buf, sizeof(buf), "%%%02X", (unsigned char)c);
      out += buf;
    }
  }
  return out;
}

String timeIST() {
  if (!gps.date.isValid() || gps.date.year() < 2024) return "time unknown";
  struct tm t = {};
  t.tm_year = gps.date.year() - 1900;
  t.tm_mon = gps.date.month() - 1;
  t.tm_mday = gps.date.day();
  t.tm_hour = gps.time.hour();
  t.tm_min = gps.time.minute();
  time_t ist = mktime(&t) + 19800;  // UTC + 5:30
  char buf[24];
  strftime(buf, sizeof(buf), "%d-%m-%Y %H:%M IST", gmtime(&ist));
  return String(buf);
}

// Save one file per contact, so a retry never repeats a delivered message
void queueAlert(const String &type, const String &note = "") {
  String msg = type + " ALERT! " + timeIST() + ". Location: ";
  if (gps.location.isValid())
    msg += "https://maps.google.com/?q=" + String(gps.location.lat(), 5) +
           "," + String(gps.location.lng(), 5);
  else
    msg += "GPS fix not available";
  msg += " " + note;

  for (int i = 0; i < CHAT_COUNT; i++) {
    String id = String(millis()) + "_" + String(esp_random()) + "_" + String(i);
    String tmp = "/" + id + ".tmp";
    File f = LittleFS.open(tmp, "w");
    if (!f) { Serial.println("LOG save failed"); continue; }
    f.println(CHAT_IDS[i]);
    f.print(msg);
    f.close();
    LittleFS.rename(tmp, "/out/" + id);
  }
  Serial.println("LOG queued " + type);
}

bool sendTelegram(const String &chat, const String &text) {
  WiFiClientSecure client;
  client.setInsecure();  // prototype only: certificate is not checked
  HTTPClient http;
  String url = String("https://api.telegram.org/bot") + BOT_TOKEN + "/sendMessage";
  if (!http.begin(client, url)) return false;
  http.addHeader("Content-Type", "application/x-www-form-urlencoded");
  int code = http.POST("chat_id=" + urlEncode(chat) + "&text=" + urlEncode(text));
  http.end();
  return code == 200;
}

// Runs as a separate task so sending does not block sensing
void senderTask(void *) {
  for (;;) {
    if (WiFi.status() == WL_CONNECTED) {
      String names[10];
      int n = 0;
      File dir = LittleFS.open("/out");
      for (File f = dir.openNextFile(); f && n < 10; f = dir.openNextFile())
        names[n++] = String("/out/") + f.name();
      dir.close();

      for (int i = 0; i < n; i++) {
        File f = LittleFS.open(names[i], "r");
        if (!f) continue;
        String chat = f.readStringUntil('\n');
        String text = f.readString();
        f.close();
        chat.trim();
        if (sendTelegram(chat, text)) LittleFS.remove(names[i]);
      }
    } else {
      WiFi.reconnect();
    }
    vTaskDelay(pdMS_TO_TICKS(5000));
  }
}

void handleDrowsy() {
  unsigned long now = millis();
  tone(PIN_BUZZER, 2000, 600);
  buzzUntil = now + 600;

  if (warnCount == 3) {
    warnTimes[0] = warnTimes[1];
    warnTimes[1] = warnTimes[2];
    warnCount = 2;
  }
  warnTimes[warnCount++] = now;

  if (warnCount == 3 && now - warnTimes[0] <= WARN_WINDOW_MS) {
    queueAlert("FATIGUE", "Driver drowsiness warnings: 3 in the last 10 minutes.");
    warnCount = 0;
  }
}

void setup() {
  Serial.begin(115200);
  gpsSerial.begin(9600, SERIAL_8N1, PIN_GPS_RX, PIN_GPS_TX);
  Wire.begin(PIN_SDA, PIN_SCL);
  mpuWrite(0x6B, 0x00);  // wake sensor
  mpuWrite(0x1C, 0x18);  // +-16 g

  pinMode(PIN_BUZZER, OUTPUT);
  pinMode(PIN_RED, OUTPUT);
  pinMode(PIN_YELLOW, OUTPUT);
  pinMode(PIN_GREEN, OUTPUT);
  pinMode(PIN_CANCEL, INPUT_PULLUP);
  pinMode(PIN_SOS, INPUT_PULLUP);

  if (!LittleFS.begin(true)) Serial.println("LOG LittleFS failed");
  LittleFS.mkdir("/out");

  WiFi.begin(WIFI_SSID, WIFI_PASS);
  xTaskCreatePinnedToCore(senderTask, "sender", 10000, NULL, 1, NULL, 0);
}

void loop() {
  unsigned long now = millis();
  while (gpsSerial.available()) gps.encode(gpsSerial.read());

  // "DROWSY" from the laptop over USB serial
  while (Serial.available()) {
    char c = Serial.read();
    if (c == '\n') {
      serialLine.trim();
      if (serialLine == "DROWSY") handleDrowsy();
      serialLine = "";
    } else if (serialLine.length() < 32) {
      serialLine += c;
    }
  }

  bool sosDown = digitalRead(PIN_SOS) == LOW;
  if (sosDown && !sosWasDown) queueAlert("SOS");
  sosWasDown = sosDown;

  if (!counting && now - lastSample >= 10) {  // 100 Hz
    lastSample = now;
    float g = readAccelG();
    bool fastEnough = TEST_MODE ||
        (gps.speed.isValid() && gps.speed.age() < 3000 &&
         gps.speed.kmph() > MIN_SPEED_KMPH);
    if (g > SPIKE_G && fastEnough && isCrash(g)) {
      counting = true;
      countStart = now;
    }
  }

  if (counting) {
    if (digitalRead(PIN_CANCEL) == LOW) {
      counting = false;
      noTone(PIN_BUZZER);
      Serial.println("LOG cancelled by driver");
    } else if (now - countStart >= COUNTDOWN_MS) {
      counting = false;
      noTone(PIN_BUZZER);
      queueAlert("CRASH");
    } else if (now >= buzzUntil) {
      tone(PIN_BUZZER, 1500, 200);
      buzzUntil = now + 400;
    }
  }

  digitalWrite(PIN_RED, counting);
  digitalWrite(PIN_YELLOW, WiFi.status() != WL_CONNECTED);
  digitalWrite(PIN_GREEN, !counting);
}
