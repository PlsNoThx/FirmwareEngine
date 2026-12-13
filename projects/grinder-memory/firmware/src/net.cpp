#include "net.h"
#include <ArduinoJson.h>
#include <AsyncJson.h>
#include <ESPAsyncWebServer.h>
#include <ESPmDNS.h>
#include <WiFi.h>
#include "config.h"
#include "dose.h"
#include "grinder.h"
#include "settings.h"
#include "webui.h"

namespace {
AsyncWebServer server(80);
AsyncWebSocket ws("/ws");
volatile bool stateDirty = false;
bool setupMode = false;

void stateJson(JsonObject o) {
  grinder::State s = grinder::state();
  o["position"] = roundf(s.position * 1000) / 1000;
  o["target"] = roundf(s.target * 1000) / 1000;
  o["homed"] = s.homed;
  o["busy"] = s.busy;
  o["running"] = s.running;
  o["error"] = s.error;
  JsonArray arr = o["presets"].to<JsonArray>();
  for (int i = 0; i < settings::presetCount(); i++) {
    const Preset &p = settings::presets()[i];
    JsonObject j = arr.add<JsonObject>();
    j["id"] = p.id;
    j["name"] = p.name;
    j["position"] = p.position;
    j["dose_s"] = p.dose_s;
    j["dose_g"] = p.dose_g;
  }
  dose::State d = dose::state();
  JsonObject g = o["dose"].to<JsonObject>();
  g["grinding"] = d.grinding;
  g["waiting"] = d.waiting;
  g["mode"] = d.mode;
  g["target"] = d.target;
  g["elapsed_s"] = roundf(d.elapsed_s * 10) / 10;
  g["scale"] = d.scale;
  if (d.scale) g["weight_g"] = roundf(d.weight_g * 10) / 10;
}

void configJson(JsonObject o) {
  const Config &c = settings::config();
  o["min_turns"] = c.min_turns;
  o["max_turns"] = c.max_turns;
  o["run_current_ma"] = c.run_current_ma;
  o["speed_tps"] = c.speed_tps;
  o["finer_requires_running"] = c.finer_requires_running;
  o["index_learned"] = c.index_learned;
  o["index_turns"] = c.index_turns;
  o["max_grind_s"] = c.max_grind_s;
  o["weight_lead_g"] = c.weight_lead_g;
  o["run_while_adjusting"] = c.run_while_adjusting;
}

String envelope(const char *type, std::function<void(JsonObject)> fill) {
  JsonDocument doc;
  doc["v"] = 1;
  doc["dev"] = "grinder";
  doc["type"] = type;
  fill(doc["data"].to<JsonObject>());
  String out;
  serializeJson(doc, out);
  return out;
}

void sendResult(AsyncWebServerRequest *req, grinder::Result r) {
  int code = 200;
  switch (r) {
    case grinder::Result::Ok: code = 200; break;
    case grinder::Result::OutOfRange: code = 400; break;
    case grinder::Result::Fault: code = 503; break;
    default: code = 409; break;
  }
  JsonDocument doc;
  doc["ok"] = r == grinder::Result::Ok;
  doc["result"] = grinder::resultText(r);
  String out;
  serializeJson(doc, out);
  req->send(code, "application/json", out);
}

// Shared by REST and WebSocket commands.
grinder::Result doGoto(JsonVariantConst body) {
  if (body["preset"].is<const char *>()) {
    const Preset *p = settings::findPreset(body["preset"]);
    if (!p) return grinder::Result::OutOfRange;
    return grinder::gotoPosition(p->position);
  }
  if (!body["position"].is<float>()) return grinder::Result::OutOfRange;
  return grinder::gotoPosition(body["position"].as<float>());
}

bool doSavePreset(JsonVariantConst body) {
  const char *id = body["id"] | "";
  const char *name = body["name"] | id;
  float pos = body["position"].is<float>() ? body["position"].as<float>() : grinder::state().position;
  float ds = body["dose_s"].is<float>() ? body["dose_s"].as<float>() : -1;
  float dg = body["dose_g"].is<float>() ? body["dose_g"].as<float>() : -1;
  return settings::upsertPreset(id, name, pos, ds, dg);
}

// {"preset":id} | {"seconds":s} | {"grams":g}, optional "position" to move there first.
// A preset uses its own position and its dose (grams if a scale is fitted, else seconds).
const char *doDose(JsonVariantConst a) {
  float pos = a["position"].is<float>() ? a["position"].as<float>() : -1;
  dose::Result r;
  if (a["preset"].is<const char *>()) {
    const Preset *p = settings::findPreset(a["preset"]);
    if (!p) return "no_preset";
    pos = p->position;
    if (p->dose_g > 0 && dose::state().scale) r = dose::grindGrams(p->dose_g, pos);
    else if (p->dose_s > 0) r = dose::grindSeconds(p->dose_s, pos);
    else return "no_dose";
  } else if (a["grams"].is<float>()) {
    r = dose::grindGrams(a["grams"].as<float>(), pos);
  } else if (a["seconds"].is<float>()) {
    r = dose::grindSeconds(a["seconds"].as<float>(), pos);
  } else {
    return "out_of_range";
  }
  return r == dose::Result::Ok ? nullptr : dose::resultText(r);
}

void sendErr(AsyncWebServerRequest *req, const char *err) {
  JsonDocument doc;
  doc["ok"] = err == nullptr;
  doc["result"] = err ? err : "ok";
  String out;
  serializeJson(doc, out);
  req->send(err ? 409 : 200, "application/json", out);
}

// {"v":1,"type":"cmd","id":N,"data":{"cmd":"goto","args":{...}}}
// -> {"v":1,"dev":"grinder","type":"ack","data":{"id":N,"ok":bool,"err":"..."}}
// For convenience args may also sit directly in data.
void handleWsMessage(AsyncWebSocketClient *client, const char *data, size_t len) {
  JsonDocument doc;
  if (deserializeJson(doc, data, len)) return;
  JsonVariantConst d = doc["data"];
  JsonVariantConst a = d["args"].is<JsonObjectConst>() ? d["args"] : d;
  const char *cmd = d["cmd"] | "";
  grinder::Result r = grinder::Result::Ok;
  const char *err = nullptr;
  if (!strcmp(cmd, "goto")) r = doGoto(a);
  else if (!strcmp(cmd, "jog")) r = grinder::jog(a["turns"] | 0.0f);
  else if (!strcmp(cmd, "nudge")) r = grinder::nudge(a["delta"] | 0.0f);
  else if (!strcmp(cmd, "stop")) grinder::stop();
  else if (!strcmp(cmd, "zero")) r = grinder::setZero();
  else if (!strcmp(cmd, "home")) r = grinder::home();
  else if (!strcmp(cmd, "save_preset")) { if (!doSavePreset(a)) err = "bad_preset"; }
  else if (!strcmp(cmd, "delete_preset")) { if (!settings::deletePreset(a["id"] | "")) err = "no_preset"; }
  else if (!strcmp(cmd, "grind")) err = doDose(a);
  else if (!strcmp(cmd, "grind_stop")) dose::stop();
  else if (!strcmp(cmd, "tare")) { if (dose::tare() != dose::Result::Ok) err = "no_scale"; }
  else if (!strcmp(cmd, "state")) {}
  else err = "unknown_cmd";
  if (!err && r != grinder::Result::Ok) err = grinder::resultText(r);
  JsonVariantConst id = doc["id"];
  client->text(envelope("ack", [&](JsonObject o) {
    o["id"] = id;
    o["ok"] = err == nullptr;
    if (err) o["err"] = err;
    else o["err"] = nullptr;
  }));
  stateDirty = true;
}

void onWs(AsyncWebSocket *, AsyncWebSocketClient *client, AwsEventType type, void *arg,
          uint8_t *data, size_t len) {
  if (type == WS_EVT_CONNECT) {
    client->text(envelope("state", stateJson));
  } else if (type == WS_EVT_DATA) {
    auto *info = (AwsFrameInfo *)arg;
    if (info->final && info->index == 0 && info->len == len && info->opcode == WS_TEXT)
      handleWsMessage(client, (const char *)data, len);
  }
}

void routes() {
  server.on("/", HTTP_GET, [](AsyncWebServerRequest *r) {
    r->send(200, "text/html", setupMode ? SETUP_HTML : INDEX_HTML);
  });
  server.on("/api/state", HTTP_GET, [](AsyncWebServerRequest *r) {
    JsonDocument doc;
    stateJson(doc.to<JsonObject>());
    String out;
    serializeJson(doc, out);
    r->send(200, "application/json", out);
  });
  server.on("/api/presets", HTTP_GET, [](AsyncWebServerRequest *r) {
    JsonDocument doc;
    stateJson(doc.to<JsonObject>());
    String out;
    serializeJson(doc["presets"], out);
    r->send(200, "application/json", out);
  });
  server.on("/api/grind/stop", HTTP_POST, [](AsyncWebServerRequest *r) {
    grinder::stop();
    sendResult(r, grinder::Result::Ok);
  });
  server.on("/api/grind/zero", HTTP_POST, [](AsyncWebServerRequest *r) {
    sendResult(r, grinder::setZero());
  });
  server.on("/api/grind/home", HTTP_POST, [](AsyncWebServerRequest *r) {
    sendResult(r, grinder::home());
  });
  server.on("/api/dose/stop", HTTP_POST, [](AsyncWebServerRequest *r) {
    dose::stop();
    sendErr(r, nullptr);
  });
  server.on("/api/scale/tare", HTTP_POST, [](AsyncWebServerRequest *r) {
    sendErr(r, dose::tare() == dose::Result::Ok ? nullptr : "no_scale");
  });
  server.addHandler(new AsyncCallbackJsonWebHandler(
      "/api/dose", [](AsyncWebServerRequest *r, JsonVariant &body) { sendErr(r, doDose(body)); }));
  server.addHandler(new AsyncCallbackJsonWebHandler(
      "/api/scale/calibrate", [](AsyncWebServerRequest *r, JsonVariant &body) {
        dose::Result res = dose::calibrateScale(body["grams"] | 0.0f);
        sendErr(r, res == dose::Result::Ok ? nullptr : dose::resultText(res));
      }));
  server.on("/api/config", HTTP_GET, [](AsyncWebServerRequest *r) {
    JsonDocument doc;
    configJson(doc.to<JsonObject>());
    String out;
    serializeJson(doc, out);
    r->send(200, "application/json", out);
  });
  server.on("^\\/api\\/presets\\/([A-Za-z0-9_-]+)$", HTTP_DELETE, [](AsyncWebServerRequest *r) {
    bool ok = settings::deletePreset(r->pathArg(0).c_str());
    stateDirty = true;
    sendResult(r, ok ? grinder::Result::Ok : grinder::Result::OutOfRange);
  });

  server.addHandler(new AsyncCallbackJsonWebHandler(
      "/api/grind/goto", [](AsyncWebServerRequest *r, JsonVariant &body) {
        sendResult(r, doGoto(body));
      }));
  server.addHandler(new AsyncCallbackJsonWebHandler(
      "/api/grind/jog", [](AsyncWebServerRequest *r, JsonVariant &body) {
        sendResult(r, grinder::jog(body["turns"] | 0.0f));
      }));
  server.addHandler(new AsyncCallbackJsonWebHandler(
      "/api/presets", [](AsyncWebServerRequest *r, JsonVariant &body) {
        bool ok = doSavePreset(body);
        stateDirty = true;
        sendResult(r, ok ? grinder::Result::Ok : grinder::Result::OutOfRange);
      }));
  server.addHandler(new AsyncCallbackJsonWebHandler(
      "/api/config", [](AsyncWebServerRequest *r, JsonVariant &body) {
        Config &c = settings::config();
        if (body["min_turns"].is<float>()) c.min_turns = constrain(body["min_turns"].as<float>(), 0.0f, 10.0f);
        if (body["max_turns"].is<float>()) c.max_turns = constrain(body["max_turns"].as<float>(), c.min_turns + 1, 200.0f);
        if (body["run_current_ma"].is<int>()) c.run_current_ma = constrain(body["run_current_ma"].as<int>(), 100, 800);
        if (body["speed_tps"].is<float>()) c.speed_tps = constrain(body["speed_tps"].as<float>(), 0.1f, 4.0f);
        if (body["finer_requires_running"].is<bool>()) c.finer_requires_running = body["finer_requires_running"];
        if (body["forget_index"] | false) c.index_learned = false;
        if (body["max_grind_s"].is<float>()) c.max_grind_s = constrain(body["max_grind_s"].as<float>(), 1.0f, 60.0f);
        if (body["run_while_adjusting"].is<bool>()) c.run_while_adjusting = body["run_while_adjusting"];
        settings::saveConfig();
        sendResult(r, grinder::Result::Ok);
      }));
  server.addHandler(new AsyncCallbackJsonWebHandler(
      "/api/wifi", [](AsyncWebServerRequest *r, JsonVariant &body) {
        settings::saveWifi(body["ssid"] | "", body["pass"] | "");
        sendResult(r, grinder::Result::Ok);
        delay(500);
        ESP.restart();
      }));

  ws.onEvent(onWs);
  server.addHandler(&ws);
  server.onNotFound([](AsyncWebServerRequest *r) { r->send(404, "text/plain", "not found"); });
}
}  // namespace

namespace net {

void begin() {
  String ssid = settings::wifiSsid();
  WiFi.setHostname(MDNS_NAME);
  if (ssid.length()) {
    WiFi.mode(WIFI_STA);
    WiFi.begin(ssid.c_str(), settings::wifiPass().c_str());
    uint32_t t0 = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - t0 < 15000) delay(200);
  }
  if (WiFi.status() != WL_CONNECTED) {
    setupMode = true;
    WiFi.mode(WIFI_AP);
    WiFi.softAP(SETUP_AP_SSID);
    Serial.printf("Setup AP '%s' at %s\n", SETUP_AP_SSID, WiFi.softAPIP().toString().c_str());
  } else {
    WiFi.setSleep(false);
    Serial.printf("Wi-Fi %s, http://%s.local/\n", WiFi.localIP().toString().c_str(), MDNS_NAME);
  }
  if (MDNS.begin(MDNS_NAME)) {
    MDNS.addService("http", "tcp", 80);
    MDNS.addService("espresso-lab", "tcp", 80);
    MDNS.addServiceTxt("espresso-lab", "tcp", "dev", "grinder");
    MDNS.addServiceTxt("espresso-lab", "tcp", "v", "1");
  }

  grinder::onStateChange([] { stateDirty = true; });
  grinder::onEvent([](const char *ev) {
    String msg = envelope("event", [&](JsonObject o) { o["event"] = ev; });
    ws.textAll(msg);
  });
  dose::onEvent([](const char *ev, float v) {
    String msg = envelope("event", [&](JsonObject o) {
      o["event"] = ev;
      o["value"] = roundf(v * 10) / 10;
    });
    ws.textAll(msg);
    stateDirty = true;
  });
  routes();
  server.begin();
}

void loop() {
  static uint32_t lastPush = 0;
  static uint32_t lastDosePush = 0;
  dose::State d = dose::state();
  if ((d.grinding || d.waiting) && millis() - lastDosePush > 250) {
    lastDosePush = millis();
    stateDirty = true;
  }
  if (stateDirty && millis() - lastPush > 150) {
    stateDirty = false;
    lastPush = millis();
    ws.textAll(envelope("state", stateJson));
  }
  ws.cleanupClients();
  // Retry Wi-Fi if it drops (station mode only).
  static uint32_t lastCheck = 0;
  if (!setupMode && millis() - lastCheck > 10000) {
    lastCheck = millis();
    if (WiFi.status() != WL_CONNECTED) WiFi.reconnect();
  }
}

}  // namespace net
