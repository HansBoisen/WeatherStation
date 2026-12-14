/*
  Wetter-Anzeige (nur API, ohne Sensor)  –  C3 Mini + 0.66" OLED
  ----------------------------------------------------------------
  Holt das aktuelle Wetter für deine Stadt von OpenWeather und zeigt es
  auf dem 0.66"-OLED (64x48) und im Serial Monitor (115200 Baud) an.
  Das Display wechselt alle 5 s zwischen zwei Seiten:
    Seite 1: Temperatur (groß), gefühlt, Wetterbeschreibung
    Seite 2: Luftfeuchte, Wind, Luftdruck, Min/Max

  Pins (wie im Carenuity-Beispiel): OLED SCL = GPIO 10, SDA = GPIO 8

  Arduino IDE:
    - Board: "ESP32C3 Dev Module" (oder "LOLIN C3 Mini")
    - Werkzeuge > "USB CDC On Boot" = Enabled
  Bibliotheken:
    - "ArduinoJson" von Benoit Blanchon (7.x)
    - "U8g2" von oliver
*/

#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <U8g2lib.h>

// ======================= HIER EINTRAGEN =======================
const char* WIFI_SSID        = "DEIN_WLAN"; 
const char* WIFI_PASSWORD    = "DEIN_WLAN_PASSWORT";
const char* OPENWEATHER_KEY  = "DEIN_OPENWEATHER_API_KEY";
const char* CITY             = "Wuerzburg,DE";

const unsigned long FETCH_INTERVAL_MS = 5UL * 60UL * 1000UL;  // alle 5 min neues Wetter
const unsigned long PAGE_INTERVAL_MS  = 5000;                 // Seitenwechsel alle 5 s
// ==============================================================

// 0.66"-OLED (SSD1306, 64x48), Software-I2C: Takt = GPIO 10, Daten = GPIO 8
U8G2_SSD1306_64X48_ER_F_SW_I2C u8g2(U8G2_R0, /* clock=*/10, /* data=*/8, U8X8_PIN_NONE);

// Muss VOR der ersten Funktion stehen (Arduino-IDE fügt dort Prototypen ein)
struct Weather {
  bool  ok = false;
  float temp = NAN, feelsLike = NAN, tempMin = NAN, tempMax = NAN;
  float humidity = NAN, pressure = NAN, wind = NAN;
  String description, city;
};

Weather weather;
int page = 0;

// ---------------- Display ----------------
void showMessage(const char* l1, const char* l2 = "", const char* l3 = "") {
  u8g2.clearBuffer();
  u8g2.setFont(u8g2_font_6x10_tf);
  u8g2.drawStr(0, 10, l1);
  u8g2.drawStr(0, 24, l2);
  u8g2.drawStr(0, 38, l3);
  u8g2.sendBuffer();
}

// Umlaute ersetzen, damit sie auf dem Display sicher lesbar sind
String ascii(String s) {
  s.replace("ä", "ae"); s.replace("ö", "oe"); s.replace("ü", "ue");
  s.replace("Ä", "Ae"); s.replace("Ö", "Oe"); s.replace("Ü", "Ue");
  s.replace("ß", "ss");
  return s;
}

void drawPage() {
  if (!weather.ok) {
    showMessage("Kein", "Wetter", "...");
    return;
  }
  char buf[16];
  u8g2.clearBuffer();

  if (page == 0) {
    // Temperatur groß
    u8g2.setFont(u8g2_font_logisoso16_tf);
    snprintf(buf, sizeof(buf), "%.1f", weather.temp);
    u8g2.drawStr(0, 18, buf);
    int x = u8g2.getStrWidth(buf) + 2;          // rechts neben der Zahl
    u8g2.drawCircle(x + 1, 3, 1);               // Gradzeichen
    u8g2.setFont(u8g2_font_6x10_tf);
    u8g2.drawStr(x + 4, 10, "C");

    u8g2.setFont(u8g2_font_5x8_tf);
    snprintf(buf, sizeof(buf), "gef. %.0fC", weather.feelsLike);
    u8g2.drawStr(0, 30, buf);
    String d = ascii(weather.description);
    u8g2.drawStr(0, 40, d.substring(0, 12).c_str());
    if (d.length() > 12) u8g2.drawStr(0, 48, d.substring(12, 24).c_str());
  } else {
    u8g2.setFont(u8g2_font_5x8_tf);
    snprintf(buf, sizeof(buf), "Feuchte %2.0f%%", weather.humidity);
    u8g2.drawStr(0, 8, buf);
    snprintf(buf, sizeof(buf), "Wind %4.1fm/s", weather.wind);
    u8g2.drawStr(0, 18, buf);
    snprintf(buf, sizeof(buf), "Druck %4.0f", weather.pressure);
    u8g2.drawStr(0, 28, buf);
    snprintf(buf, sizeof(buf), "Min %5.1fC", weather.tempMin);
    u8g2.drawStr(0, 38, buf);
    snprintf(buf, sizeof(buf), "Max %5.1fC", weather.tempMax);
    u8g2.drawStr(0, 48, buf);
  }
  u8g2.sendBuffer();
}

// ---------------- Wetter holen ----------------
bool fetchWeather() {
  String url = String("https://api.openweathermap.org/data/2.5/weather?q=") + CITY +
               "&units=metric&lang=de&appid=" + OPENWEATHER_KEY;

  WiFiClientSecure client;
  client.setInsecure();              // einfach gehalten: kein Zertifikats-Check
  HTTPClient http;
  http.begin(client, url);
  http.useHTTP10(true);              // kein "chunked" -> JSON direkt aus dem Stream
  int code = http.GET();

  if (code != 200) {
    Serial.printf("OpenWeather-Fehler: HTTP %d", code);
    if (code == 401) Serial.print("  (API-Key falsch oder noch nicht aktiv)");
    if (code == 404) Serial.print("  (Stadt nicht gefunden)");
    Serial.println();
    http.end();
    return false;                    // alte Werte bleiben stehen
  }

  JsonDocument filter;
  filter["name"] = true;
  filter["main"] = true;             // temp, feels_like, temp_min, temp_max, pressure, humidity
  filter["wind"]["speed"] = true;
  filter["weather"][0]["description"] = true;

  JsonDocument doc;
  DeserializationError err =
      deserializeJson(doc, http.getStream(), DeserializationOption::Filter(filter));
  http.end();
  if (err) {
    Serial.printf("JSON-Fehler: %s\n", err.c_str());
    return false;
  }

  weather.temp        = doc["main"]["temp"]       | NAN;
  weather.feelsLike   = doc["main"]["feels_like"] | NAN;
  weather.tempMin     = doc["main"]["temp_min"]   | NAN;
  weather.tempMax     = doc["main"]["temp_max"]   | NAN;
  weather.humidity    = doc["main"]["humidity"]   | NAN;
  weather.pressure    = doc["main"]["pressure"]   | NAN;
  weather.wind        = doc["wind"]["speed"]      | NAN;
  weather.description = doc["weather"][0]["description"].as<String>();
  weather.city        = doc["name"].as<String>();
  weather.ok = true;
  return true;
}

void printWeather() {
  Serial.println("\n================== WETTER ==================");
  Serial.printf("Ort:          %s\n", weather.city.c_str());
  Serial.printf("Wetter:       %s\n", weather.description.c_str());
  Serial.printf("Temperatur:   %.1f C (gefuehlt %.1f C)\n", weather.temp, weather.feelsLike);
  Serial.printf("Min / Max:    %.1f C / %.1f C\n", weather.tempMin, weather.tempMax);
  Serial.printf("Luftfeuchte:  %.0f %%\n", weather.humidity);
  Serial.printf("Luftdruck:    %.0f hPa\n", weather.pressure);
  Serial.printf("Wind:         %.1f m/s (%.0f km/h)\n", weather.wind, weather.wind * 3.6f);
  Serial.println("============================================");
}

// ---------------- WLAN ----------------
void connectWiFi() {
  Serial.printf("Verbinde mit WLAN \"%s\" ", WIFI_SSID);
  showMessage("WLAN", "verbinde..");
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  WiFi.setTxPower(WIFI_POWER_8_5dBm);   // C3-Mini-Fix, hilft auch gegen Brownouts
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
  }
  Serial.print("\nVerbunden, IP: ");
  Serial.println(WiFi.localIP());
}

void updateWeather() {
  showMessage("Hole", "Wetter...");
  if (fetchWeather()) printWeather();
  drawPage();
}

// ---------------- Arduino ----------------
unsigned long lastFetch = 0, lastPage = 0;

void setup() {
  Serial.begin(115200);
  delay(1500);
  Serial.println("\nWetter-Anzeige - C3 Mini");

  u8g2.begin();
  showMessage("Wetter", "Anzeige", "Start...");

  connectWiFi();
  updateWeather();
  lastFetch = lastPage = millis();
}

void loop() {
  if (WiFi.status() != WL_CONNECTED) connectWiFi();

  if (millis() - lastFetch >= FETCH_INTERVAL_MS) {
    lastFetch = millis();
    updateWeather();
  }
  if (millis() - lastPage >= PAGE_INTERVAL_MS) {
    lastPage = millis();
    page = 1 - page;
    drawPage();
  }
}