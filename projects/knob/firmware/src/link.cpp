#include "link.h"

#include <ESPmDNS.h>
#include <HTTPClient.h>
#include <Preferences.h>
#include <WebServer.h>
#include <WebSocketsClient.h>
#include <WiFi.h>

LelitState gLelit;
GrinderState gGrinder;
std::vector<BeanInfo> gBeans;
volatile uint32_t gModelSeq = 0;
bool gSetupMode = false;

static Preferences prefs;
static String pin;
static WebSocketsClient lelitWs, grinderWs;
static IPAddress lelitIp, grinderIp;
static uint32_t lastResolve = 0;
static bool needBeans = false;
static uint32_t cmdId = 0;
static WebServer* setupServer = nullptr;

// ------------------------------------------------------------------ parsing
static void onLelitMessage(const uint8_t* data, size_t len) {
  JsonDocument doc;
  if (deserializeJson(doc, data, len)) return;
  const char* type = doc["type"] | "";
  JsonObjectConst d = doc["data"];
  if (!strcmp(type, "state")) {
    gLelit.state = d["state"] | "--";
    gLelit.temp = d["temp_ok"] | false ? d["temp"].as<float>() : NAN;
    gLelit.setpoint = d["setpoint"] | NAN;
    gLelit.pressure = d["pressure"] | 0.0f;
    gLelit.brewTemp = d["brew_temp"].isNull() ? NAN : d["brew_temp"].as<float>();
    gLelit.shotMs = d["shot_ms"] | 0;
    gLelit.fault = d["fault"].isNull() ? "" : d["fault"].as<String>();
    const String bean = d["bean"] | "";
    if (bean != gLelit.bean) needBeans = true;
    gLelit.bean = bean;
    gLelit.autotuning = d["autotuning"] | false;
    gLelit.stockHeater = strcmp(d["heater"] | "stock", "pid") != 0;
    gModelSeq++;
  } else if (!strcmp(type, "event")) {
    gModelSeq++;
  }
}

static void onGrinderMessage(const uint8_t* data, size_t len) {
  JsonDocument doc;
  if (deserializeJson(doc, data, len)) return;
  if (strcmp(doc["type"] | "", "state") != 0) return;
  JsonObjectConst d = doc["data"];
  gGrinder.position = d["position"] | NAN;
  gGrinder.target = d["target"] | NAN;
  gGrinder.homed = d["homed"] | false;
  gGrinder.busy = d["busy"] | false;
  gGrinder.error = d["error"].isNull() ? "" : d["error"].as<String>();
  JsonObjectConst dose = d["dose"];
  gGrinder.dosing = dose["grinding"] | false;
  gGrinder.doseMode = dose["mode"] | "";
  gGrinder.doseTarget = dose["target"] | 0.0f;
  gGrinder.doseElapsed = dose["elapsed_s"] | 0.0f;
  gGrinder.doseWeight = dose["weight_g"].isNull() ? NAN : dose["weight_g"].as<float>();
  if (d["presets"].is<JsonArrayConst>()) {
    gGrinder.presets.clear();
    for (JsonObjectConst p : d["presets"].as<JsonArrayConst>())
      gGrinder.presets.push_back({p["id"] | "", p["name"] | "", p["position"] | 0.0f});
  }
  gModelSeq++;
}

// ------------------------------------------------------------------ commands
static void sendCmd(WebSocketsClient& ws, bool online, const char* cmd, const JsonDocument& args) {
  if (!online) return;
  JsonDocument doc;
  doc["v"] = 1;
  doc["type"] = "cmd";
  doc["id"] = ++cmdId;
  if (pin.length()) doc["pin"] = pin;
  doc["data"]["cmd"] = cmd;
  doc["data"]["args"] = args;
  String s;
  serializeJson(doc, s);
  ws.sendTXT(s);
}

void lelitCmd(const char* cmd, const JsonDocument& args) { sendCmd(lelitWs, gLelit.online, cmd, args); }
void grinderCmd(const char* cmd, const JsonDocument& args) { sendCmd(grinderWs, gGrinder.online, cmd, args); }

static void fetchBeans() {
  if (!gLelit.online) return;
  HTTPClient http;
  http.begin("http://" + lelitIp.toString() + "/api/beans");
  http.setTimeout(2000);
  if (http.GET() == 200) {
    JsonDocument doc;
    if (!deserializeJson(doc, http.getString())) {
      gBeans.clear();
      for (JsonObjectConst b : doc.as<JsonArrayConst>())
        gBeans.push_back({b["name"] | "", b["brew_temp"] | 93.0f, b["grind"]["position"] | NAN,
                          b["dose_s"] | 0.0f, b["dose_g"] | 0.0f});
      gModelSeq++;
    }
  }
  http.end();
}

void linkSaveBeanGrind(const String& bean, float position) {
  if (!gLelit.online) return;
  HTTPClient http;
  const String url = "http://" + lelitIp.toString() + "/api/beans";
  http.begin(url);
  if (http.GET() != 200) { http.end(); return; }
  JsonDocument doc;
  const bool ok = !deserializeJson(doc, http.getString());
  http.end();
  if (!ok) return;
  for (JsonObject b : doc.as<JsonArray>())
    if (bean == (b["name"] | "")) b["grind"]["position"] = position;
  String body;
  serializeJson(doc, body);
  http.begin(url);
  http.addHeader("Content-Type", "application/json");
  if (pin.length()) http.addHeader("X-Pin", pin);
  http.PUT(body);
  http.end();
  needBeans = true;
}

// ------------------------------------------------------------------ setup AP
static const char SETUP_HTML[] = R"HTML(<!doctype html><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Knob setup</title><body style="font:16px system-ui;max-width:420px;margin:40px auto;padding:0 16px">
<h2>Knob Wi-Fi setup</h2><form method="post" action="/save">
<input name="ssid" placeholder="Wi-Fi name" required style="width:100%;padding:10px;margin:6px 0">
<input name="pass" type="password" placeholder="Password" style="width:100%;padding:10px;margin:6px 0">
<input name="pin" placeholder="Controller PIN (if set)" style="width:100%;padding:10px;margin:6px 0">
<button style="width:100%;padding:10px">Save and reboot</button></form></body>)HTML";

static void startSetupAp() {
  gSetupMode = true;
  WiFi.mode(WIFI_AP);
  WiFi.softAP("espKnob-setup");
  setupServer = new WebServer(80);
  setupServer->on("/", [] { setupServer->send(200, "text/html", SETUP_HTML); });
  setupServer->on("/save", HTTP_POST, [] {
    prefs.putString("ssid", setupServer->arg("ssid"));
    prefs.putString("pass", setupServer->arg("pass"));
    prefs.putString("pin", setupServer->arg("pin"));
    setupServer->send(200, "text/plain", "Saved, rebooting.");
    delay(500);
    ESP.restart();
  });
  setupServer->begin();
}

// ------------------------------------------------------------------ lifecycle
void linkBegin() {
  prefs.begin("knob", false);
  const String ssid = prefs.getString("ssid", "");
  pin = prefs.getString("pin", "");
  if (ssid.isEmpty()) return startSetupAp();
  WiFi.mode(WIFI_STA);
  WiFi.setHostname("espknob");
  WiFi.begin(ssid.c_str(), prefs.getString("pass", "").c_str());
  WiFi.setSleep(true);  // modem sleep between packets: big battery saving

  lelitWs.onEvent([](WStype_t t, uint8_t* p, size_t len) {
    if (t == WStype_CONNECTED) { gLelit.online = true; needBeans = true; gModelSeq++; }
    else if (t == WStype_DISCONNECTED) { gLelit.online = false; gModelSeq++; }
    else if (t == WStype_TEXT) onLelitMessage(p, len);
  });
  grinderWs.onEvent([](WStype_t t, uint8_t* p, size_t len) {
    if (t == WStype_CONNECTED) { gGrinder.online = true; gModelSeq++; }
    else if (t == WStype_DISCONNECTED) { gGrinder.online = false; gModelSeq++; }
    else if (t == WStype_TEXT) onGrinderMessage(p, len);
  });
}

static void resolveAndConnect() {
  static bool mdnsUp = false;
  if (!mdnsUp) mdnsUp = MDNS.begin("espknob");
  if (!lelitIp) {
    lelitIp = MDNS.queryHost("esplelit", 1000);
    if (lelitIp) {
      lelitWs.begin(lelitIp.toString(), 80, "/ws");
      lelitWs.setReconnectInterval(3000);
      lelitWs.enableHeartbeat(5000, 2000, 2);
    }
  }
  if (!grinderIp) {
    grinderIp = MDNS.queryHost("grinder", 1000);
    if (grinderIp) {
      grinderWs.begin(grinderIp.toString(), 80, "/ws");
      grinderWs.setReconnectInterval(3000);
      grinderWs.enableHeartbeat(5000, 2000, 2);
    }
  }
}

void linkLoop() {
  if (gSetupMode) { setupServer->handleClient(); return; }
  if (WiFi.status() != WL_CONNECTED) return;
  if ((!lelitIp || !grinderIp) && millis() - lastResolve > 10000) {
    lastResolve = millis();
    resolveAndConnect();
  }
  if (lelitIp) lelitWs.loop();
  if (grinderIp) grinderWs.loop();
  if (needBeans) { needBeans = false; fetchBeans(); }
}
