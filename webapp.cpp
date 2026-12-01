#include "webapp.h"

#include <ArduinoJson.h>
#include <WebServer.h>
#include <WiFi.h>

#include "fetcher.h"
#include "settings.h"
#include "ui.h"
#include "webapp_html.h"

namespace webapp {
namespace {

WebServer server(80);
uint32_t restartAtMs = 0;

void sendJson(int code, const JsonDocument &doc) {
  String out;
  serializeJson(doc, out);
  server.send(code, "application/json", out);
}

String formatLocal(time_t t) {
  if (!t) return "";
  struct tm tm;
  localtime_r(&t, &tm);
  char buf[24];
  strftime(buf, sizeof buf, "%d.%m.%Y %H:%M", &tm);
  return buf;
}

void handleRoot() { server.send_P(200, "text/html; charset=utf-8", WEBAPP_HTML); }

void handleGetConfig() { server.send(200, "application/json", settings::configJson()); }

void handlePostConfig() {
  String err = settings::setConfigJson(server.arg("plain"));
  if (!err.isEmpty()) {
    server.send(400, "text/plain; charset=utf-8", err);
    return;
  }
  fetcher::refreshNow();  // picks up the new config immediately
  server.send(200, "application/json", settings::configJson());
}

void handleResetConfig() {
  String err = settings::resetConfig();
  if (!err.isEmpty()) {
    server.send(500, "text/plain; charset=utf-8", err);
    return;
  }
  fetcher::refreshNow();
  server.send(200, "application/json", settings::configJson());
}

void handleResolve() {
  server.send(200, "text/plain; charset=utf-8", fetcher::resolveUrl(server.arg("url"), time(nullptr)));
}

void handleTest() {
  JsonDocument req;
  if (deserializeJson(req, server.arg("plain"))) {
    server.send(400, "text/plain", "invalid JSON");
    return;
  }
  String tmpl = req["url"] | "";
  if (!(tmpl.startsWith("http://") || tmpl.startsWith("https://"))) {
    server.send(400, "text/plain; charset=utf-8", "URL muss mit http:// oder https:// beginnen");
    return;
  }
  String url = fetcher::resolveUrl(tmpl, time(nullptr));
  Reading r = fetcher::fetchOnce(url, "Test");

  JsonDocument doc;
  doc["url"] = url;
  doc["ok"] = r.state == Reading::State::Ok;
  if (r.state == Reading::State::Ok) {
    doc["value"] = r.value;
    doc["sampled"] = formatLocal(r.sampledAt);
    if (!isnan(r.prev)) {
      doc["prev"] = r.prev;
      doc["prevSampled"] = formatLocal(r.prevAt);
    }
  }
  doc["error"] = r.error;
  sendJson(200, doc);
}

void handleStatus() {
  FetchStatus fs = fetcher::status();
  JsonDocument doc;
  doc["ssid"] = WiFi.SSID();
  doc["rssi"] = WiFi.RSSI();
  doc["ip"] = WiFi.localIP().toString();
  doc["uptime"] = millis() / 1000;
  doc["heapInternal"] = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
  doc["heapPsram"] = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
  doc["lastFetch"] = formatLocal(fs.lastCycle);
  doc["nextFetch"] = formatLocal(fs.nextCycle);
  doc["running"] = fs.running;
  const time_t lock = settings::lockUntil();
  doc["lockUntil"] = time(nullptr) < lock ? formatLocal(lock) : "";
  sendJson(200, doc);
}

void handleLog() {
  JsonDocument doc;
  JsonArray arr = doc.to<JsonArray>();
  for (const LogEntry &e : fetcher::log()) {
    JsonObject o = arr.add<JsonObject>();
    o["at"] = formatLocal(e.at);
    o["source"] = e.source;
    o["url"] = e.url;
    o["ok"] = e.ok;
    o["detail"] = e.detail;
    o["ms"] = e.ms;
    o["heapFree"] = e.heapFree;
    o["heapBlock"] = e.heapBlock;
  }
  sendJson(200, doc);
}

void handleRefresh() {
  fetcher::refreshNow();
  server.send(204);
}

void handleForgetWifi() {
  settings::clearWifi();
  server.send(200, "text/plain; charset=utf-8", "WLAN vergessen, Setup startet …");
  ui::showMessage("Wassermonitor", "WLAN vergessen – starte Setup …");
  restartAtMs = millis() + 1500;
}

}  // namespace

void begin() {
  server.on("/", HTTP_GET, handleRoot);
  server.on("/api/config", HTTP_GET, handleGetConfig);
  server.on("/api/config", HTTP_POST, handlePostConfig);
  server.on("/api/config/reset", HTTP_POST, handleResetConfig);
  server.on("/api/resolve", HTTP_GET, handleResolve);
  server.on("/api/test", HTTP_POST, handleTest);
  server.on("/api/status", HTTP_GET, handleStatus);
  server.on("/api/log", HTTP_GET, handleLog);
  server.on("/api/refresh", HTTP_POST, handleRefresh);
  server.on("/api/wifi/forget", HTTP_POST, handleForgetWifi);
  server.onNotFound([] { server.send(404, "text/plain", "not found"); });
  server.begin();
}

void loop() {
  server.handleClient();
  if (restartAtMs && (int32_t)(millis() - restartAtMs) >= 0) ESP.restart();
}

}  // namespace webapp
