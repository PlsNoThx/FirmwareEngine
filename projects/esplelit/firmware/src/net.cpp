#include "net.h"

#include <ArduinoJson.h>
#include <AsyncJson.h>
#include <DNSServer.h>
#include <ESPAsyncWebServer.h>
#include <ESPmDNS.h>
#include <HTTPClient.h>
#include <WiFi.h>

#include "app.h"
#include "storage.h"
#include "web_ui.h"

static AsyncWebServer server(80);
static AsyncWebSocket ws("/ws");
static DNSServer dns;
static NetConfig cfg;
static bool apMode = false;
static uint32_t lastPush = 0, lastSeq = 0;

// Grinder move requested by the API; performed from netLoop (blocking HTTP is
// not allowed inside async handlers).
static volatile bool grindPending = false;
static float grindTarget = NAN;
static IPAddress grinderIp;
static uint32_t grinderResolvedAt = 0;

static const char* kDev = "lelit";

// ---------------------------------------------------------------- helpers
static bool authorized(AsyncWebServerRequest* req) {
  if (cfg.pin.isEmpty()) return true;
  if (req->hasHeader("X-Pin") && req->header("X-Pin") == cfg.pin) return true;
  if (req->hasParam("pin") && req->getParam("pin")->value() == cfg.pin) return true;
  return false;
}

static void statusToJson(JsonObject d) {
  d["state"] = core::stateName(gStatus.state);
  d["temp"] = serialized(String(gStatus.temp, 1));
  d["temp_ok"] = gStatus.tempOk;
  d["setpoint"] = serialized(String(gStatus.setpoint, 1));
  d["heat"] = serialized(String(gStatus.heat, 2));
  d["pressure"] = serialized(String(gStatus.pressure, 1));
  d["shot_ms"] = gStatus.shotMs;
  d["steam"] = gStatus.steam;
  d["autotuning"] = gStatus.autotuning;
  d["heater"] = gStatus.pidInControl ? "pid" : "stock";
  if (isnan(gStatus.brewTemp)) d["brew_temp"] = nullptr; else d["brew_temp"] = serialized(String(gStatus.brewTemp, 1));
  if (isnan(gStatus.offsetSuggested)) d["offset_suggested"] = nullptr;
  else d["offset_suggested"] = serialized(String(gStatus.offsetSuggested, 1));
  d["offset_shots"] = gStatus.offsetShots;
  d["offset"] = serialized(String(gSettings.brewOffset, 1));
  if (gStatus.fault == core::Fault::None) d["fault"] = nullptr;
  else d["fault"] = core::faultName(gStatus.fault);
  d["bean"] = gActiveBean;
  d["uptime"] = millis() / 1000;
}

static String envelope(const char* type, const std::function<void(JsonObject)>& fill) {
  JsonDocument doc;
  doc["v"] = 1;
  doc["dev"] = kDev;
  doc["type"] = type;
  fill(doc["data"].to<JsonObject>());
  String out;
  serializeJson(doc, out);
  return out;
}

static int findBean(const char* name) {
  for (int i = 0; i < gBeanCount; i++)
    if (strcmp(gBeans[i].name, name) == 0) return i;
  return -1;
}

// ---------------------------------------------------------------- commands
// One implementation used by both REST and WebSocket. Returns "" on success
// or an error string. Takes gLock itself.
static String runCommand(const String& cmd, JsonObjectConst data) {
  String err;
  xSemaphoreTake(gLock, portMAX_DELAY);
  if (cmd == "power") {
    controlPower(data["on"] | false);
  } else if (cmd == "setpoint") {
    JsonDocument tmp;
    if (data["brew"].is<float>()) tmp["brewSetpoint"] = data["brew"];
    if (data["steam"].is<float>()) tmp["steamSetpoint"] = data["steam"];
    settingsFromJson(gSettings, tmp.as<JsonObjectConst>());
    storageSaveSettings();
  } else if (cmd == "reset_fault") {
    controlResetFault();
  } else if (cmd == "autotune") {
    controlAutotune(data["start"] | true);
  } else if (cmd == "apply_offset") {
    if (!controlApplyLearnedOffset()) err = "no shots measured yet";
  } else if (cmd == "select_bean") {
    const int i = findBean(data["name"] | "");
    if (i < 0) {
      err = "unknown bean";
    } else {
      strlcpy(gActiveBean, gBeans[i].name, sizeof(gActiveBean));
      gSettings.brewSetpoint = gBeans[i].brewTemp;
      storageSaveSettings();
      if (!isnan(gBeans[i].grind.position) && !(data["skip_grinder"] | false)) {
        grindTarget = gBeans[i].grind.position;
        grindPending = true;
      }
    }
  } else {
    err = "unknown cmd";
  }
  xSemaphoreGive(gLock);
  return err;
}

static void replyResult(AsyncWebServerRequest* req, const String& err) {
  if (err.isEmpty()) req->send(200, "application/json", "{\"ok\":true}");
  else req->send(400, "application/json", "{\"ok\":false,\"err\":\"" + err + "\"}");
}

static void addCommandRoute(const char* path, const char* cmd) {
  auto* h = new AsyncCallbackJsonWebHandler(path, [cmd](AsyncWebServerRequest* req, JsonVariant& body) {
    if (!authorized(req)) return req->send(401);
    replyResult(req, runCommand(cmd, body.as<JsonObjectConst>()));
  });
  server.addHandler(h);
}

// ---------------------------------------------------------------- websocket
static void onWsEvent(AsyncWebSocket*, AsyncWebSocketClient* client, AwsEventType type, void* arg,
                      uint8_t* data, size_t len) {
  if (type == WS_EVT_CONNECT) {
    xSemaphoreTake(gLock, portMAX_DELAY);
    String s = envelope("state", statusToJson);
    xSemaphoreGive(gLock);
    client->text(s);
    return;
  }
  if (type != WS_EVT_DATA) return;
  auto* info = (AwsFrameInfo*)arg;
  if (!info->final || info->index != 0 || info->len != len || info->opcode != WS_TEXT) return;

  JsonDocument doc;
  if (deserializeJson(doc, data, len)) return;
  if (doc["type"] != "cmd") return;
  if (!cfg.pin.isEmpty() && doc["pin"] != cfg.pin) {
    client->text(envelope("ack", [&](JsonObject d) { d["id"] = doc["id"]; d["ok"] = false; d["err"] = "pin"; }));
    return;
  }
  const String err = runCommand(doc["data"]["cmd"] | "", doc["data"]["args"].as<JsonObjectConst>());
  client->text(envelope("ack", [&](JsonObject d) {
    d["id"] = doc["id"];
    d["ok"] = err.isEmpty();
    if (!err.isEmpty()) d["err"] = err;
  }));
}

// ---------------------------------------------------------------- routes
static void setupRoutes() {
  server.on("/", HTTP_GET, [](AsyncWebServerRequest* req) {
    req->send(200, "text/html", apMode ? WIFI_SETUP_HTML : INDEX_HTML);
  });

  server.on("/api/state", HTTP_GET, [](AsyncWebServerRequest* req) {
    xSemaphoreTake(gLock, portMAX_DELAY);
    String s = envelope("state", statusToJson);
    xSemaphoreGive(gLock);
    req->send(200, "application/json", s);
  });

  server.on("/api/settings", HTTP_GET, [](AsyncWebServerRequest* req) {
    JsonDocument doc;
    xSemaphoreTake(gLock, portMAX_DELAY);
    settingsToJson(gSettings, doc.to<JsonObject>());
    xSemaphoreGive(gLock);
    String s;
    serializeJson(doc, s);
    req->send(200, "application/json", s);
  });
  server.addHandler(new AsyncCallbackJsonWebHandler("/api/settings", [](AsyncWebServerRequest* req, JsonVariant& body) {
    if (!authorized(req)) return req->send(401);
    xSemaphoreTake(gLock, portMAX_DELAY);
    settingsFromJson(gSettings, body.as<JsonObjectConst>());
    controlSettingsChanged();
    storageSaveSettings();
    xSemaphoreGive(gLock);
    replyResult(req, "");
  }));

  server.on("/api/beans", HTTP_GET, [](AsyncWebServerRequest* req) {
    JsonDocument doc;
    JsonArray arr = doc.to<JsonArray>();
    xSemaphoreTake(gLock, portMAX_DELAY);
    for (int i = 0; i < gBeanCount; i++) beanToJson(gBeans[i], arr.add<JsonObject>());
    xSemaphoreGive(gLock);
    String s;
    serializeJson(doc, s);
    req->send(200, "application/json", s);
  });
  // PUT replaces the whole list (simple and atomic).
  auto* beansPut = new AsyncCallbackJsonWebHandler("/api/beans", [](AsyncWebServerRequest* req, JsonVariant& body) {
    if (!authorized(req)) return req->send(401);
    if (!body.is<JsonArray>()) return replyResult(req, "expected array");
    xSemaphoreTake(gLock, portMAX_DELAY);
    gBeanCount = 0;
    for (JsonObjectConst o : body.as<JsonArrayConst>()) {
      if (gBeanCount >= kMaxBeans) break;
      if (beanFromJson(gBeans[gBeanCount], o)) gBeanCount++;
    }
    storageSaveBeans();
    xSemaphoreGive(gLock);
    replyResult(req, "");
  });
  beansPut->setMethod(HTTP_PUT);
  server.addHandler(beansPut);

  addCommandRoute("/api/power", "power");
  addCommandRoute("/api/setpoint", "setpoint");
  addCommandRoute("/api/beans/select", "select_bean");
  addCommandRoute("/api/fault/reset", "reset_fault");
  addCommandRoute("/api/autotune", "autotune");
  addCommandRoute("/api/offset/apply", "apply_offset");

  // Wi-Fi setup (works in AP mode and normal mode).
  server.on("/api/wifi", HTTP_POST, [](AsyncWebServerRequest* req) {
    if (!apMode && !authorized(req)) return req->send(401);
    NetConfig c = cfg;
    if (req->hasParam("ssid", true)) c.ssid = req->getParam("ssid", true)->value();
    if (req->hasParam("pass", true)) c.pass = req->getParam("pass", true)->value();
    if (req->hasParam("pin", true)) c.pin = req->getParam("pin", true)->value();
    storageSaveNetConfig(c);
    req->send(200, "text/plain", "Saved. Rebooting and joining " + c.ssid + " ...");
    delay(500);
    ESP.restart();
  });

  server.onNotFound([](AsyncWebServerRequest* req) {
    if (apMode) return req->redirect("/");  // captive portal
    req->send(404);
  });

  ws.onEvent(onWsEvent);
  server.addHandler(&ws);
}

// ---------------------------------------------------------------- Wi-Fi
static void startAp() {
  apMode = true;
  WiFi.mode(WIFI_AP);
  WiFi.softAP("espLELIT-setup");
  dns.start(53, "*", WiFi.softAPIP());
}

void netBegin() {
  cfg = storageNetConfig();
  WiFi.setHostname("esplelit");
  if (cfg.ssid.isEmpty()) {
    startAp();
  } else {
    WiFi.mode(WIFI_STA);
    WiFi.begin(cfg.ssid.c_str(), cfg.pass.c_str());
    const uint32_t t0 = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - t0 < 60000) delay(250);
    if (WiFi.status() != WL_CONNECTED) startAp();
  }
  if (!apMode) {
    MDNS.begin("esplelit");
    MDNS.addService("http", "tcp", 80);
    MDNS.addService("espresso-lab", "tcp", 80);
    MDNS.addServiceTxt("espresso-lab", "tcp", "dev", "lelit");
    MDNS.addServiceTxt("espresso-lab", "tcp", "v", "1");
  }
  setupRoutes();
  server.begin();
}

// ---------------------------------------------------------------- grinder
static void sendGrinderGoto(float position) {
  if (!grinderIp || millis() - grinderResolvedAt > 10UL * 60UL * 1000UL) {
    grinderIp = MDNS.queryHost("grinder", 1500);
    grinderResolvedAt = millis();
  }
  if (!grinderIp) {
    ws.textAll(envelope("event", [](JsonObject d) { d["event"] = "grinder_unreachable"; }));
    return;
  }
  HTTPClient http;
  http.begin("http://" + grinderIp.toString() + "/api/grind/goto");
  http.addHeader("Content-Type", "application/json");
  http.setTimeout(2000);
  const int code = http.POST("{\"position\":" + String(position, 3) + "}");
  http.end();
  ws.textAll(envelope("event", [&](JsonObject d) {
    d["event"] = "grinder_goto";
    d["position"] = position;
    d["http"] = code;  // 200 ok, 409 grinder not zeroed
  }));
  if (code <= 0) grinderIp = IPAddress();  // re-resolve next time
}

// ---------------------------------------------------------------- loop
void netLoop() {
  if (apMode) dns.processNextRequest();
  ws.cleanupClients();

  Event e;
  while (xQueueReceive(gEvents, &e, 0) == pdTRUE) {
    ws.textAll(envelope("event", [&](JsonObject d) {
      switch (e.type) {
        case EventType::ShotStart: d["event"] = "shot_start"; break;
        case EventType::ShotEnd: d["event"] = "shot_end"; d["shot_ms"] = e.value; break;
        case EventType::Fault: d["event"] = "fault"; d["fault"] = core::faultName((core::Fault)e.value); break;
        case EventType::AutotuneDone: d["event"] = "autotune_done"; break;
      }
    }));
  }

  if (grindPending) {
    grindPending = false;
    sendGrinderGoto(grindTarget);
  }

  // State push: 4 Hz while heating/brewing, 1 Hz otherwise.
  xSemaphoreTake(gLock, portMAX_DELAY);
  const bool active = gStatus.state != core::State::Standby && gStatus.state != core::State::Ready;
  const uint32_t interval = active ? 250 : 1000;
  String s;
  if (ws.count() && millis() - lastPush >= interval && gStatus.seq != lastSeq) {
    s = envelope("state", statusToJson);
    lastSeq = gStatus.seq;
    lastPush = millis();
  }
  xSemaphoreGive(gLock);
  if (s.length()) ws.textAll(s);
}
