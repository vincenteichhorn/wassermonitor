#include "provisioning.h"

#include <DNSServer.h>
#include <WebServer.h>
#include <WiFi.h>
#include <esp_random.h>

#include "settings.h"
#include "ui.h"

namespace provisioning {
namespace {

constexpr const char *AP_SSID = "Wassermonitor-Setup";
constexpr uint32_t RETRY_STORED_AFTER_MS = 5 * 60 * 1000;

WebServer server(80);
DNSServer dns;
String apPass;
String networkOptions;  // <option> list from the scan before the AP started
bool haveStoredWifi = false;
uint32_t startedMs = 0;
uint32_t restartAtMs = 0;

String randomPassword() {
  static const char ALPHABET[] = "abcdefghkmnpqrstuvwxyz23456789";  // unambiguous
  String p;
  for (int i = 0; i < 10; i++) p += ALPHABET[esp_random() % (sizeof(ALPHABET) - 1)];
  return p;
}

String htmlEscape(const String &s) {
  String out;
  out.reserve(s.length());
  for (size_t i = 0; i < s.length(); i++) {
    char ch = s[i];
    switch (ch) {
      case '&': out += "&amp;"; break;
      case '<': out += "&lt;"; break;
      case '>': out += "&gt;"; break;
      case '"': out += "&quot;"; break;
      case '\'': out += "&#39;"; break;
      default: out += ch;
    }
  }
  return out;
}

void scanNetworks() {
  WiFi.mode(WIFI_STA);
  int n = WiFi.scanNetworks();
  networkOptions = "";
  for (int i = 0; i < n; i++) {
    String ssid = WiFi.SSID(i);
    if (ssid.isEmpty() || networkOptions.indexOf("value=\"" + htmlEscape(ssid) + "\"") >= 0) continue;
    networkOptions += "<option value=\"" + htmlEscape(ssid) + "\">" + WiFi.RSSI(i) + " dBm</option>";
  }
  WiFi.scanDelete();
}

const char PAGE_HEAD[] PROGMEM = R"HTML(<!doctype html><html lang="de"><head>
<meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Wassermonitor einrichten</title><style>
body{margin:0;min-height:100vh;font-family:system-ui,sans-serif;color:#eef6f7;
background:linear-gradient(#06141e,#0c3442);display:flex;align-items:center;justify-content:center}
main{width:min(420px,100% - 32px);padding:28px 0}
h1{font-weight:500;letter-spacing:.02em;margin:0}p{color:#8db2bf}
label{display:block;margin:18px 0 6px;color:#8db2bf;font-size:14px}
input{box-sizing:border-box;width:100%;padding:12px 14px;border-radius:12px;border:1px solid #ffffff26;
background:#ffffff0f;color:#eef6f7;font-size:16px}
button{margin-top:24px;width:100%;padding:13px;border:0;border-radius:12px;background:#5be3c3;
color:#06141e;font-size:16px;font-weight:600}
.err{color:#ffb766}
</style></head><body><main>)HTML";

void sendPage(const String &body) {
  String html = FPSTR(PAGE_HEAD);
  html += body;
  html += "</main></body></html>";
  server.send(200, "text/html; charset=utf-8", html);
}

void handleRoot() {
  String body =
      "<h1>Wassermonitor</h1><p>Mit dem Heim-WLAN verbinden. Die Daten bleiben nur auf dem Gerät.</p>"
      "<form method=post action=/save>"
      "<label for=s>WLAN-Name (SSID)</label>"
      "<input id=s name=ssid list=nets required maxlength=32 autocomplete=off>"
      "<datalist id=nets>" + networkOptions + "</datalist>"
      "<label for=p>Passwort</label>"
      "<input id=p name=pass type=password maxlength=63 autocomplete=off>"
      "<button>Speichern und neu starten</button></form>";
  sendPage(body);
}

void handleSave() {
  String ssid = server.arg("ssid");
  String pass = server.arg("pass");
  ssid.trim();
  String error;
  if (ssid.isEmpty() || ssid.length() > 32) error = "Bitte einen WLAN-Namen (max. 32 Zeichen) angeben.";
  else if (!pass.isEmpty() && (pass.length() < 8 || pass.length() > 63))
    error = "Das Passwort muss 8–63 Zeichen lang sein (oder leer bei offenem WLAN).";
  else if (!settings::saveWifi(ssid, pass))
    error = "Speichern fehlgeschlagen.";

  if (!error.isEmpty()) {
    sendPage("<h1>Wassermonitor</h1><p class=err>" + htmlEscape(error) + "</p><p><a href=/ style=color:#7fd3f5>Zurück</a></p>");
    return;
  }
  sendPage("<h1>Gespeichert</h1><p>Der Monitor startet jetzt neu und verbindet sich mit <b>" +
           htmlEscape(ssid) + "</b>. Dieses Setup-WLAN verschwindet.</p>");
  ui::showMessage("Gespeichert", "Starte neu …");
  restartAtMs = millis() + 1500;  // let the response go out first
}

// Captive portal: every unknown URL (OS connectivity checks) goes to the form.
void handleNotFound() {
  server.sendHeader("Location", "http://" + WiFi.softAPIP().toString() + "/", true);
  server.send(302, "text/plain", "");
}

}  // namespace

void begin(const String &reason) {
  String ssid, pass;
  haveStoredWifi = settings::loadWifi(ssid, pass);

  ui::showMessage("Wassermonitor", "Suche WLAN-Netze …");
  scanNetworks();

  apPass = randomPassword();
  WiFi.mode(WIFI_AP);
  WiFi.softAP(AP_SSID, apPass.c_str());
  delay(100);
  dns.start(53, "*", WiFi.softAPIP());

  server.on("/", HTTP_GET, handleRoot);
  server.on("/save", HTTP_POST, handleSave);
  server.onNotFound(handleNotFound);
  server.begin();

  startedMs = millis();
  Serial.printf("[setup] AP '%s' pass '%s' at %s\n", AP_SSID, apPass.c_str(),
                WiFi.softAPIP().toString().c_str());
  ui::showSetup(AP_SSID, apPass, reason);
}

void loop() {
  dns.processNextRequest();
  server.handleClient();

  if (restartAtMs && (int32_t)(millis() - restartAtMs) >= 0) ESP.restart();

  // Stored network temporarily down (router reboot)? Retry it periodically
  // as long as nobody is using the setup hotspot.
  if (haveStoredWifi && !restartAtMs && WiFi.softAPgetStationNum() == 0 &&
      millis() - startedMs > RETRY_STORED_AFTER_MS) {
    ESP.restart();
  }
}

}  // namespace provisioning
