/*
  ======================================================================
   BreezeCheck  -  ESP32
   Detects an open window/door while the AC is on and sends a phone
   notification through the free ntfy app. The BreezeCheck website
   (on GitHub Pages) shows the live readings and takes the settings,
   through the free HiveMQ message service (MQTT).
  ======================================================================

  WIRING
   DHT11      +  -> 3V3
              out -> D4
              -  -> GND
   RC-38A     wire 1 -> D26  (code holds D26 LOW so it acts as GND)
              wire 2 -> D27
   NEO-6M     VCC -> VIN
              GND -> GND
              TX  -> D16   (ESP32 receives here)
              RX  -> D17   (ESP32 sends here)
   (TX0/RX0 stay free so uploading keeps working.)

  LIBRARIES  (Sketch > Include Library > Manage Libraries...)
   - "DHT sensor library" by Adafruit  (also install "Adafruit Unified Sensor")
   - "TinyGPSPlus" by Mikal Hart
   - "PubSubClient" by Nick O'Leary

  BOARD
   Tools > Board > esp32 > "ESP32 Dev Module"

  USING IT
   1. Upload.
   2. On the laptop, join the WiFi "BreezeCheck-Setup". The setup page opens
      (or go to http://192.168.4.1). Pick your WiFi, type the password
      (and username if it needs one), click Connect.
   3. BreezeCheck-Setup switches off after ~10 s, the laptop goes back to its
      normal WiFi, and the BreezeCheck website opens by itself.
   Everything (WiFi and settings) is forgotten when the ESP32 is switched
   off, so do step 2 again after each restart.
  ======================================================================
*/

#include <WiFi.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <Preferences.h>
#include <PubSubClient.h>
#include <DHT.h>
#include <TinyGPSPlus.h>
#include <ESPmDNS.h>     // to find phones / tablets / computers on the same WiFi
#include "page.h"   // the WiFi setup page (in the second tab)

// ---- The BreezeCheck website ----
const char* WEBSITE_URL = "https://maryamarif1811.github.io/BreezeCheck/";

// ---- Message service linking the ESP32 and the website ----
const char* MQTT_HOST = "broker.hivemq.com";
const int   MQTT_PORT = 1883;

// ---- WiFi setup ----
const char* SETUP_NETWORK_NAME = "BreezeCheck-Setup";   // the ESP32's own WiFi

// ---- Pins ----
const int DHT_PIN      = 4;   // D4
const int REED_GND_PIN = 26;  // D26 (acts as ground)
const int REED_PIN     = 27;  // D27 (reads the switch)
const int GPS_RX_PIN   = 16;  // D16 <- GPS TX
const int GPS_TX_PIN   = 17;  // D17 -> GPS RX

// ---- Settings ----
// The RC-38A reads HIGH when its two halves are apart (window open).
// If the website shows "Open" when the window is closed, change HIGH to LOW.
const int REED_OPEN_LEVEL = HIGH;

const float         MIN_DIFFERENCE   = 2.0;                  // °C warmer than AC = "hot"
const unsigned long TEMP_INTERVAL_MS = 2500;                 // read DHT11 every 2.5 s
const unsigned long REMIND_EVERY_MS  = 10UL * 60UL * 1000UL; // repeat alert every 10 min
const double        GPS_MOVE_METERS  = 15.0;                 // update location if moved > 15 m
const unsigned long STATUS_EVERY_MS  = 3000;                 // send readings to the website

// ---- Objects ----
DHT          dht(DHT_PIN, DHT11);
TinyGPSPlus  gps;
WebServer    server(80);
DNSServer    dnsServer;
Preferences  prefs;            // only used to wipe settings saved by older versions
WiFiClient   mqttNet;
PubSubClient mqtt(mqttNet);

// ---- Variables named in the project instructions ----
double AC_temperature = NAN;   // typed in on the website (box 3)
String AC_text        = "";    // exactly as typed (any number of decimals), for showing
String Item_name      = "";    // typed in on the website (box 4)
String GPS_location   = "";    // "latitude,longitude", updated when it changes

// ---- Other state ----
String deviceId;                // unique ID of this ESP32 (from its chip)
String ntfyTopic;               // ntfy topic for alerts
String mqttBase;                // "breezecheck/<deviceId>"
bool   ntfyDone     = false;    // box 2 done
bool   acOn         = true;     // AC on/off switch on the live page (off = no alerts)
String addedDevices = "";       // box 1: added devices, separated by ";"

float  roomTemperature = NAN;
float  roomHumidity    = NAN;
bool   isOpen          = false;
bool   isHot           = false;
bool   alertActive     = false;

unsigned long lastTempRead   = 0;
unsigned long lastAlertSent  = 0;
unsigned long lastStatusSent = 0;
unsigned long lastMqttTry    = 0;
int           lastReedRaw    = -1;
unsigned long reedChangedAt  = 0;
bool          statusChanged  = true;

double lastLat = 0, lastLng = 0;
bool   haveLocation = false;

// Approximate location from the internet (used only while the GPS has no fix)
String        approxLocation = "";      // "latitude,longitude"
String        approxPlace    = "";      // e.g. "Dubai, United Arab Emirates"
unsigned long lastApproxTry  = 0;

// WiFi state
String        pendingSsid, pendingPass, pendingUser;
int           connectState     = 0;     // 0 idle, 1 connecting, 2 connected, 3 failed
unsigned long connectStartedAt = 0;
bool          setupMode        = false; // the BreezeCheck-Setup WiFi is on
bool          disconnectAsked  = false; // the website pressed Disconnect
String        serialLine;               // command coming from the website over USB
unsigned long setupCloseAt     = 0;     // when to switch BreezeCheck-Setup off
bool findAsked                 = false; // website asked: which devices are on this WiFi?
bool mdnsStarted               = false;
bool fromSetupPage             = false; // WiFi chosen on the BreezeCheck-Setup page (not USB)

// ======================================================================
//  Helpers
// ======================================================================

String jsonEscape(const String& s) {
  String out;
  out.reserve(s.length() + 8);
  for (size_t i = 0; i < s.length(); i++) {
    char c = s[i];
    if (c == '"' || c == '\\') { out += '\\'; out += c; }
    else if (c == '\n') out += "\\n";
    else if (c == '\r') out += "\\r";
    else if ((uint8_t)c < 0x20) out += ' ';
    else out += c;
  }
  return out;
}

String numOrNull(float v, int decimals) {
  return isnan(v) ? String("null") : String(v, decimals);
}

String websiteLink() { return String(WEBSITE_URL) + "?id=" + deviceId; }

// Sends a notification to the ntfy app. Returns true if ntfy accepted it.
bool sendNtfy(const String& title, const String& message,
              const char* priority, const char* tags, bool mapsButton,
              const String& clickUrl = "") {
  if (WiFi.status() != WL_CONNECTED) return false;

  WiFiClientSecure client;
  client.setInsecure();               // skip certificate check (keeps it simple)
  HTTPClient http;
  if (!http.begin(client, "https://ntfy.sh/" + ntfyTopic)) return false;

  http.addHeader("Title", title);
  http.addHeader("Priority", priority);
  http.addHeader("Tags", tags);
  String where = haveLocation ? GPS_location : approxLocation;   // exact, or approximate
  if (mapsButton && where.length()) {
    String maps = "https://www.google.com/maps/search/?api=1&query=" + where;
    http.addHeader("Click", maps);    // tapping the notification opens Maps
    http.addHeader("Actions", "view, Open in Maps, " + maps);
  }
  if (clickUrl.length()) http.addHeader("Click", clickUrl);

  int code = http.POST(message);
  http.end();
  Serial.printf("ntfy -> %d\n", code);
  return code == 200;
}

// ======================================================================
//  Sensors
// ======================================================================

void readTemperature() {
  float t = dht.readTemperature();
  float h = dht.readHumidity();
  if (!isnan(t)) roomTemperature = t;
  if (!isnan(h)) roomHumidity = h;
  if (isnan(t)) Serial.println("DHT11: no reading (check wiring)");
}

void readReedSwitch() {
  int raw = digitalRead(REED_PIN);
  if (raw != lastReedRaw) { lastReedRaw = raw; reedChangedAt = millis(); }
  if (millis() - reedChangedAt >= 50) {          // 50 ms debounce
    bool nowOpen = (raw == REED_OPEN_LEVEL);
    if (nowOpen != isOpen) {
      isOpen = nowOpen;
      statusChanged = true;
      Serial.println(isOpen ? "Magnet: OPEN" : "Magnet: CLOSED");
    }
  }
}

void readGps() {
  while (Serial2.available()) gps.encode(Serial2.read());

  if (gps.location.isUpdated() && gps.location.isValid()) {
    double lat = gps.location.lat();
    double lng = gps.location.lng();
    if (!haveLocation ||
        TinyGPSPlus::distanceBetween(lat, lng, lastLat, lastLng) > GPS_MOVE_METERS) {
      lastLat = lat; lastLng = lng; haveLocation = true;
      GPS_location = String(lat, 6) + "," + String(lng, 6);
      statusChanged = true;
      Serial.println("GPS_location = " + GPS_location);
    }
  }
}

// Asks ip-api.com (free, no account) roughly where this internet connection is.
// Only used while the GPS has no fix; accurate to about the city/area.
void fetchApproxLocation() {
  lastApproxTry = millis();
  HTTPClient http;
  if (!http.begin("http://ip-api.com/json/?fields=status,lat,lon,city,country")) return;
  int code = http.GET();
  String body = code == 200 ? http.getString() : "";
  http.end();
  if (body.indexOf("\"success\"") < 0) return;
  auto field = [&](const char* key) -> String {
    String k = String("\"") + key + "\":";
    int i = body.indexOf(k); if (i < 0) return "";
    i += k.length();
    bool quoted = body[i] == '"'; if (quoted) i++;
    int j = i;
    while (j < (int)body.length() && (quoted ? body[j] != '"' : (body[j] != ',' && body[j] != '}'))) j++;
    return body.substring(i, j);
  };
  String lat = field("lat"), lon = field("lon");
  if (!lat.length() || !lon.length()) return;
  approxLocation = lat + "," + lon;
  approxPlace = field("city") + ", " + field("country");
  statusChanged = true;
  Serial.println("Approximate location (GPS not found yet): " + approxPlace);
}

// ======================================================================
//  Alert logic
// ======================================================================

void checkAlert() {
  bool ready = acOn && !isnan(AC_temperature) && Item_name.length() > 0;
  isHot = ready && !isnan(roomTemperature) &&
          (roomTemperature - AC_temperature) >= MIN_DIFFERENCE;
  bool shouldAlert = ready && isOpen && isHot;

  if (shouldAlert) {
    if (!alertActive || millis() - lastAlertSent >= REMIND_EVERY_MS) {
      float diff = roomTemperature - (float)AC_temperature;
      String msg = Item_name + " is open\n";
      msg += "Room is " + String(roomTemperature, 1) + "°C, " +
             String(diff, 1) + "°C warmer than the AC (" +
             AC_text + "°C).";
      if (!haveLocation) {
        msg += "\nGPS location not found.";
        if (approxPlace.length()) msg += " Approximate location: " + approxPlace;
      }

      bool ok = sendNtfy("BreezeCheck alert", msg, "high", "warning,snowflake", true);
      // If sending failed, try again in 30 s instead of waiting 10 min
      lastAlertSent = ok ? millis() : millis() - REMIND_EVERY_MS + 30000UL;
    }
    if (!alertActive) statusChanged = true;
    alertActive = true;
  } else if (alertActive && !acOn) {
    alertActive = false;        // AC switched off: stop alerting quietly
    statusChanged = true;
  } else if (alertActive) {
    alertActive = false;
    statusChanged = true;
    String why = isOpen ? "The room has cooled down." : (Item_name + " is closed.");
    sendNtfy("BreezeCheck: all good", why, "default", "white_check_mark", false);
  }
}

// ======================================================================
//  Link to the website (MQTT through HiveMQ)
// ======================================================================
//  breezecheck/<id>/status  <- ESP32 sends its readings (kept for new visitors)
//  breezecheck/<id>/online  <- "1" / "0" (set to "0" by HiveMQ if the ESP32 drops)
//  breezecheck/<id>/set     -> website sends settings, e.g. "ac=24", "item=Bedroom window"

void publishStatus() {
  if (!mqtt.connected()) return;
  String j = "{";
  j += "\"ac\":"        + (isnan(AC_temperature) ? String("null") : AC_text) + ",";
  j += "\"acText\":\""   + jsonEscape(AC_text) + "\",";
  j += "\"item\":\""    + jsonEscape(Item_name) + "\",";
  j += "\"ntfyDone\":"  + String(ntfyDone ? "true" : "false") + ",";
  j += "\"acOn\":"      + String(acOn ? "true" : "false") + ",";
  j += "\"topic\":\""   + ntfyTopic + "\",";
  j += "\"devices\":\"" + jsonEscape(addedDevices) + "\",";
  j += "\"room\":"      + numOrNull(roomTemperature, 1) + ",";
  j += "\"humidity\":"  + numOrNull(roomHumidity, 0) + ",";
  j += "\"open\":"      + String(isOpen ? "true" : "false") + ",";
  j += "\"hot\":"       + String(isHot ? "true" : "false") + ",";
  j += "\"alert\":"     + String(alertActive ? "true" : "false") + ",";
  j += "\"gps\":\""     + GPS_location + "\",";
  j += "\"approx\":\""  + approxLocation + "\",";
  j += "\"approxPlace\":\"" + jsonEscape(approxPlace) + "\",";
  j += "\"sats\":"      + String(gps.satellites.isValid() ? gps.satellites.value() : 0) + ",";
  j += "\"wifi\":\""    + jsonEscape(WiFi.SSID()) + "\",";
  j += "\"uptime\":"    + String(millis() / 1000);
  j += "}";
  mqtt.publish((mqttBase + "/status").c_str(), j.c_str(), true);
  lastStatusSent = millis();
  statusChanged = false;
}

// Applies one setting sent by the website, e.g. key "ac", value "24"
void applySetting(const String& key, const String& value) {
  if (key == "ac") {
    // keep only a plain number like 24, -3 or 24.375 (any number of decimals)
    String v = value; v.trim();
    bool ok = v.length() > 0 && v.length() <= 40;
    bool dot = false, digit = false;
    for (size_t i = 0; ok && i < v.length(); i++) {
      char c = v[i];
      if (c >= '0' && c <= '9') digit = true;
      else if (c == '.' && !dot && digit && i + 1 < v.length()) dot = true;
      else if (c == '-' && i == 0) {}
      else ok = false;
    }
    int first = (v[0] == '-') ? 1 : 0;   // no leading zeros like "007" (breaks JSON)
    if (ok && (int)v.length() > first + 1 && v[first] == '0' && v[first + 1] != '.') ok = false;
    if (ok && digit) { AC_temperature = atof(v.c_str()); AC_text = v; }
  } else if (key == "item") {
    String v = value; v.trim();
    // up to 240 characters on the website; emoji / Arabic etc. take up to 4 bytes each
    if (v.length() > 0 && v.length() <= 960) Item_name = v;
  } else if (key == "acOn") {
    acOn = (value == "1");
    checkAlert();
  } else if (key == "findDevices") {
    findAsked = true;
  } else if (key == "disconnect") {
    disconnectAsked = (value == "1");   // handled in loop()
  } else if (key == "ntfy") {
    ntfyDone = (value == "1");
  } else if (key == "addDevice") {
    String v = value; v.replace(";", ",");
    if (v.length() > 0 && v.length() <= 200 && addedDevices.indexOf(v) < 0 &&
        addedDevices.length() + v.length() < 1500) {     // keeps the status message small enough
      if (addedDevices.length() > 0) addedDevices += ";";
      addedDevices += v;
    }
  }
  statusChanged = true;
  Serial.println("Website set " + key + " = " + value);
}

void onMqttMessage(char* topic, byte* payload, unsigned int length) {
  String msg;
  for (unsigned int i = 0; i < length; i++) msg += (char)payload[i];
  int eq = msg.indexOf('=');
  if (eq > 0) applySetting(msg.substring(0, eq), msg.substring(eq + 1));
}

void manageMqtt() {
  if (WiFi.status() != WL_CONNECTED) return;
  if (!mqtt.connected()) {
    if (millis() - lastMqttTry < 5000) return;      // retry every 5 s
    lastMqttTry = millis();
    String clientId = "breezecheck-" + deviceId + "-" + String(random(0xffff), HEX);
    String willTopic = mqttBase + "/online";
    if (mqtt.connect(clientId.c_str(), willTopic.c_str(), 0, true, "0")) {
      Serial.println("Linked to the BreezeCheck website.");
      mqtt.publish(willTopic.c_str(), "1", true);
      mqtt.subscribe((mqttBase + "/set").c_str());
      statusChanged = true;
    } else {
      Serial.printf("Website link failed (%d), retrying...\n", mqtt.state());
      return;
    }
  }
  mqtt.loop();
  if (statusChanged || millis() - lastStatusSent >= STATUS_EVERY_MS) publishStatus();
}

// ======================================================================
//  WiFi
// ======================================================================

// ---- WiFi setup from the website over the USB cable ----
//  The website ("Connect ESP32 to WiFi" button) sends lines like these over USB.
//  Text values are sent as hex so any WiFi name or password works.
//    BC:HELLO                         -> BC:HI:<1 if on WiFi>:<ID>:<WiFi name hex>
//    BC:SCAN                          -> BC:NET:<name hex>:<signal>:<open 1/0>:<username 1/0> ... BC:SCANDONE
//    BC:CONNECT:<name>:<user>:<pass>  -> BC:CONNECTING, then BC:OK:<ID>:<name hex> or BC:FAIL

String toHex(const String& s) {
  const char* h = "0123456789abcdef";
  String out;
  for (size_t i = 0; i < s.length(); i++) {
    uint8_t c = (uint8_t)s[i];
    out += h[c >> 4];
    out += h[c & 15];
  }
  return out;
}

String fromHex(const String& h) {
  String out;
  for (size_t i = 0; i + 1 < h.length(); i += 2) {
    char buf[3] = { h[i], h[i + 1], 0 };
    out += (char)strtol(buf, nullptr, 16);
  }
  return out;
}

void startConnecting(const String& ssid, const String& user, const String& pass);

void handleSerialCommand(const String& line) {
  if (line == "BC:HELLO") {
    bool on = WiFi.status() == WL_CONNECTED;
    Serial.println("BC:HI:" + String(on ? 1 : 0) + ":" + deviceId + ":" + (on ? toHex(WiFi.SSID()) : String("")));
  } else if (line == "BC:SCAN") {
    int n = WiFi.scanNetworks();
    for (int i = 0; i < n; i++) {
      String s = WiFi.SSID(i);
      if (s.length() == 0) continue;
      wifi_auth_mode_t a = WiFi.encryptionType(i);
      Serial.println("BC:NET:" + toHex(s) + ":" + String(WiFi.RSSI(i)) + ":" +
                     String(a == WIFI_AUTH_OPEN ? 1 : 0) + ":" +
                     String(a == WIFI_AUTH_WPA2_ENTERPRISE ? 1 : 0));
    }
    WiFi.scanDelete();
    Serial.println("BC:SCANDONE");
  } else if (line.startsWith("BC:CONNECT:")) {
    String rest = line.substring(11);
    int a = rest.indexOf(':');
    int b = rest.indexOf(':', a + 1);
    if (a < 0 || b < 0) { Serial.println("BC:FAIL"); return; }
    Serial.println("BC:CONNECTING");
    fromSetupPage = false;
    startConnecting(fromHex(rest.substring(0, a)), fromHex(rest.substring(a + 1, b)),
                    fromHex(rest.substring(b + 1)));
  }
}

void readSerial() {
  while (Serial.available()) {
    char c = Serial.read();
    if (c == '\n' || c == '\r') {
      serialLine.trim();
      if (serialLine.startsWith("BC:")) handleSerialCommand(serialLine);
      serialLine = "";
    } else if (serialLine.length() < 400) {
      serialLine += c;
    }
  }
}

// Joins a WiFi. With a username it uses the school/office kind (WPA2-Enterprise, PEAP).
void beginWifi(const String& ssid, const String& user, const String& pass) {
  WiFi.disconnect();
  delay(100);
  if (user.length())
    WiFi.begin(ssid.c_str(), WPA2_AUTH_PEAP, user.c_str(), user.c_str(), pass.c_str());
  else
    WiFi.begin(ssid.c_str(), pass.c_str());
}

void startConnecting(const String& ssid, const String& user, const String& pass) {
  setupCloseAt = 0;
  pendingSsid = ssid;
  pendingUser = user;
  pendingPass = pass;
  connectState = 1;
  connectStartedAt = millis();
  Serial.println("Connecting to " + pendingSsid + "...");
  beginWifi(pendingSsid, pendingUser, pendingPass);
}

// ---- BreezeCheck-Setup WiFi and its setup page ----

void startSetupMode() {
  if (setupMode) return;
  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP(SETUP_NETWORK_NAME);
  delay(200);
  dnsServer.start(53, "*", WiFi.softAPIP());   // makes the setup page pop up
  setupMode = true;
  setupCloseAt = 0;
  Serial.println();
  Serial.println("WiFi setup: on the laptop, join the WiFi \"" + String(SETUP_NETWORK_NAME) + "\"");
  Serial.println("then open http://" + WiFi.softAPIP().toString() + " and pick your WiFi.");
}

void stopSetupMode() {
  dnsServer.stop();
  WiFi.softAPdisconnect(true);
  setupMode = false;
  setupCloseAt = 0;
  Serial.println("Setup network closed.");
}

void handleRoot() {
  // On BreezeCheck-Setup (before WiFi is set up): the setup page.
  // Otherwise: send people to the BreezeCheck website.
  if (setupMode && server.client().localIP() == WiFi.softAPIP() && WiFi.status() != WL_CONNECTED) {
    server.send_P(200, "text/html; charset=utf-8", WIFI_PAGE_HTML);
  } else {
    server.sendHeader("Location", websiteLink(), true);
    server.send(302, "text/plain", "");
  }
}

// Lists nearby WiFi networks
void handleWifiScan() {
  int n = WiFi.scanNetworks();
  String j = "[";
  for (int i = 0; i < n; i++) {
    String s = WiFi.SSID(i);
    if (s.length() == 0) continue;
    bool dup = false;
    for (int k = 0; k < i; k++) if (WiFi.SSID(k) == s) { dup = true; break; }
    if (dup) continue;
    wifi_auth_mode_t a = WiFi.encryptionType(i);
    if (j.length() > 1) j += ",";
    j += "{\"ssid\":\"" + jsonEscape(s) + "\",\"rssi\":" + String(WiFi.RSSI(i)) +
         ",\"open\":" + String(a == WIFI_AUTH_OPEN ? "true" : "false") +
         ",\"enterprise\":" + String(a == WIFI_AUTH_WPA2_ENTERPRISE ? "true" : "false") + "}";
  }
  j += "]";
  WiFi.scanDelete();
  server.send(200, "application/json", j);
}

// Starts connecting to the WiFi chosen on the setup page
void handleWifiSave() {
  String ssid = server.arg("ssid");
  if (ssid.length() == 0 || ssid.length() > 32) { server.send(400, "text/plain", "Choose a WiFi network"); return; }
  String user = server.arg("user");
  user.trim();
  server.send(200, "text/plain", "ok");
  delay(100);
  fromSetupPage = true;
  startConnecting(ssid, user, server.arg("pass"));
}

// Setup page "Done" pressed: now switch BreezeCheck-Setup off, so the
// laptop / phone goes back to its normal WiFi
void handleWifiFinish() {
  server.send(200, "text/plain", "ok");
  if (connectState == 2) setupCloseAt = millis() + 1500UL;
}

void handleWifiStatus() {
  String j = "{\"state\":" + String(connectState) +
             ",\"ssid\":\"" + jsonEscape(pendingSsid) + "\"" +
             ",\"url\":\"" + websiteLink() + "\"}";
  server.send(200, "application/json", j);
}

// Phones and laptops check a few web addresses when joining a WiFi;
// sending them to the setup page makes it pop up automatically.
void handleNotFound() {
  if (setupMode && server.client().localIP() == WiFi.softAPIP()) {
    server.sendHeader("Location", "http://" + WiFi.softAPIP().toString() + "/", true);
    server.send(302, "text/plain", "");
  } else {
    server.send(404, "text/plain", "Not found");
  }
}

// Finishes a connection started from the setup page
void manageWifi() {
  if (setupMode) dnsServer.processNextRequest();
  // Switch BreezeCheck-Setup off (after USB connecting, or after the setup
  // page's Done button), so the laptop goes back to its normal WiFi
  if (setupCloseAt && millis() > setupCloseAt && WiFi.status() == WL_CONNECTED) stopSetupMode();

  if (connectState != 1) return;
  if (WiFi.status() == WL_CONNECTED && WiFi.SSID() == pendingSsid) {
    connectState = 2;
    // USB: switch BreezeCheck-Setup off by itself. Setup page: wait for its Done button.
    if (setupMode && !fromSetupPage) setupCloseAt = millis() + 10000UL;
    Serial.println("BC:OK:" + deviceId + ":" + toHex(pendingSsid));
    Serial.println("Connected to " + pendingSsid + "! BreezeCheck website:");
    Serial.println("   " + websiteLink());
    if (ntfyDone)
      sendNtfy("BreezeCheck is online", "Connected to " + pendingSsid + ". Tap to open the website.",
               "default", "white_check_mark", false, websiteLink());
  } else if (millis() - connectStartedAt > (pendingUser.length() ? 35000UL : 20000UL)) {
    connectState = 3;
    WiFi.disconnect();
    Serial.println("BC:FAIL");
    Serial.println("Could not connect to " + pendingSsid + " (wrong username/password?)");
  }
}

// ======================================================================
//  Setup & loop
// ======================================================================

// Website pressed "Disconnect": leave the WiFi, forget everything, and turn the
// BreezeCheck-Setup WiFi back on so it can be connected again.
void disconnectSession() {
  disconnectAsked = false;
  if (mdnsStarted) { MDNS.end(); mdnsStarted = false; }
  Serial.println("Disconnected from the website - resetting.");
  if (mqtt.connected()) {
    mqtt.publish((mqttBase + "/online").c_str(), "0", true);
    mqtt.publish((mqttBase + "/status").c_str(), "", true);   // clear the last readings
    mqtt.disconnect();
  }
  AC_temperature = NAN; AC_text = ""; Item_name = ""; ntfyDone = false; addedDevices = ""; acOn = true;
  alertActive = false; connectState = 0; fromSetupPage = false; pendingSsid = ""; pendingPass = ""; pendingUser = "";
  WiFi.disconnect();
  delay(200);
  startSetupMode();
}

// ----------------------------------------------------------------------
//  "Can't find your device?": list the devices on the same WiFi.
//  Phones, tablets, computers and TVs announce themselves on the WiFi
//  (Apple devices, Chromecast / Android TVs, shared computers...).
//  The names are sent to the website on  breezecheck/<id>/found
// ----------------------------------------------------------------------
void findWifiDevices() {
  if (WiFi.status() != WL_CONNECTED || !mqtt.connected()) return;
  if (!mdnsStarted) { mdnsStarted = MDNS.begin(("breezecheck-" + deviceId).c_str()); }
  const char* services[] = { "_companion-link", "_airplay", "_googlecast", "_smb",
                             "_device-info", "_workstation", "_spotify-connect" };
  const int MAX_FOUND = 20;
  String found[MAX_FOUND];
  int count = 0;
  for (const char* svc : services) {
    mqtt.loop();                       // stay connected while searching
    mdns_result_t* results = nullptr;
    if (mdns_query_ptr(svc, "_tcp", 1500, 20, &results) != ESP_OK) continue;
    for (mdns_result_t* r = results; r && count < MAX_FOUND; r = r->next) {
      String name = r->instance_name ? r->instance_name : "";
      for (size_t t = 0; t < r->txt_count; t++)          // Chromecast / Android TV: friendly name
        if (r->txt[t].key && String(r->txt[t].key) == "fn" && r->txt[t].value) name = r->txt[t].value;
      if (name.length() == 0 && r->hostname) name = r->hostname;
      int cut = name.indexOf(" [");                       // "laptop [aa:bb:cc...]" -> "laptop"
      if (cut > 0) name = name.substring(0, cut);
      name.trim();
      if (name.length() == 0 || name.indexOf("breezecheck") >= 0) continue;
      bool dup = false;
      for (int i = 0; i < count; i++) if (found[i].equalsIgnoreCase(name)) dup = true;
      if (!dup) found[count++] = name;
    }
    mdns_query_results_free(results);
  }
  String j = "[";
  for (int i = 0; i < count; i++) j += (i ? ",\"" : "\"") + jsonEscape(found[i]) + "\"";
  j += "]";
  mqtt.publish((mqttBase + "/found").c_str(), j.c_str());
  Serial.println("Devices on the WiFi: " + j);
}

void setup() {
  Serial.begin(115200);
  delay(300);
  Serial.println("\n=== BreezeCheck ===");

  pinMode(REED_GND_PIN, OUTPUT);
  digitalWrite(REED_GND_PIN, LOW);
  pinMode(REED_PIN, INPUT_PULLUP);

  dht.begin();
  Serial2.begin(9600, SERIAL_8N1, GPS_RX_PIN, GPS_TX_PIN);

  // Everything starts fresh on every restart (nothing is remembered).
  // This also wipes anything an older version had saved.
  prefs.begin("breezecheck", false);
  prefs.clear();
  prefs.end();

  // Unique ID from this ESP32's chip: used for the website link and ntfy
  uint64_t chip = ESP.getEfuseMac();
  char buf[16];
  snprintf(buf, sizeof(buf), "%04x%08x", (unsigned)(chip >> 32) & 0xFFFF, (unsigned)(chip & 0xFFFFFFFF));
  deviceId  = buf;
  ntfyTopic = "breezecheck-" + deviceId;
  mqttBase  = "breezecheck/" + deviceId;
  Serial.println("BreezeCheck ID: " + deviceId);
  Serial.println("Website: " + websiteLink());

  mqtt.setServer(MQTT_HOST, MQTT_PORT);
  mqtt.setCallback(onMqttMessage);
  mqtt.setBufferSize(4096);   // room for long Unicode names
  mqtt.setKeepAlive(15);

  // WiFi is chosen on the setup page every time; nothing is remembered
  WiFi.persistent(false);
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);   // reconnects by itself if the WiFi drops briefly
  WiFi.disconnect();
  startSetupMode();              // turns on the BreezeCheck-Setup WiFi

  server.on("/",                HTTP_GET,  handleRoot);
  server.on("/api/wifi/scan",   HTTP_GET,  handleWifiScan);
  server.on("/api/wifi/save",   HTTP_POST, handleWifiSave);
  server.on("/api/wifi/status", HTTP_GET,  handleWifiStatus);
  server.on("/api/wifi/finish", HTTP_POST, handleWifiFinish);
  server.onNotFound(handleNotFound);
  server.begin();

  readTemperature();
  Serial.println("BC:READY");
}

void loop() {
  readSerial();
  server.handleClient();
  readReedSwitch();
  readGps();
  manageWifi();
  manageMqtt();
  if (disconnectAsked) disconnectSession();
  if (findAsked) { findAsked = false; findWifiDevices(); }

  // No GPS fix yet: get an approximate location (first try after 20 s, then every 30 min)
  if (!haveLocation && WiFi.status() == WL_CONNECTED &&
      millis() - lastApproxTry > (approxLocation.length() ? 30UL * 60UL * 1000UL : 20000UL)) {
    fetchApproxLocation();
  }

  if (millis() - lastTempRead >= TEMP_INTERVAL_MS) {
    lastTempRead = millis();
    float before = roomTemperature;
    readTemperature();
    if (roomTemperature != before) statusChanged = true;
    checkAlert();
  }
}
