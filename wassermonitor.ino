// Wassermonitor — Waveshare ESP32-S3-Touch-LCD-4.3
//
// Boot: connect to the stored WiFi. Without credentials (or if connecting
// fails) a setup hotspot with captive portal is started; saving restarts.
// Normal mode: background fetcher + configuration web app + monitor UI.
//
// Tasks: LVGL (core 1, display.cpp), fetcher (core 0, fetcher.cpp),
// Arduino loop task = web server.

#include <ESPmDNS.h>
#include <WiFi.h>

#include "display.h"
#include "fetcher.h"
#include "provisioning.h"
#include "settings.h"
#include "ui.h"
#include "webapp.h"

// TLS handshakes for the web app's "Test" button run on the loop task.
SET_LOOP_TASK_STACK_SIZE(16 * 1024);

constexpr const char *HOSTNAME = "wassermonitor";
constexpr const char *TIMEZONE = "CET-1CEST,M3.5.0,M10.5.0/3";  // Europe/Berlin
constexpr uint32_t WIFI_CONNECT_TIMEOUT_MS = 20000;

static bool setupMode = false;

static bool connectWifi(const String &ssid, const String &pass) {
  WiFi.persistent(false);  // credentials live in our own NVS namespace
  WiFi.mode(WIFI_STA);
  WiFi.setHostname(HOSTNAME);
  WiFi.setAutoReconnect(true);
  WiFi.begin(ssid.c_str(), pass.c_str());
  const uint32_t start = millis();
  while (millis() - start < WIFI_CONNECT_TIMEOUT_MS) {
    if (WiFi.status() == WL_CONNECTED) return true;
    delay(200);
  }
  return false;
}

static void startSetup(const String &reason) {
  WiFi.disconnect(true);
  setupMode = true;
  provisioning::begin(reason);
}

void setup() {
  Serial.begin(115200);
  Serial.println("\n=== Wassermonitor ===");

  // Before the display: mounting (and formatting the config partition on
  // first boot) writes flash, which stalls the RGB scan-out.
  settings::begin();
  if (!display::begin()) {
    Serial.println("FATAL: display init failed");
    for (;;) delay(1000);
  }

  String ssid, pass;
  if (!settings::loadWifi(ssid, pass)) {
    startSetup("");
    return;
  }

  ui::showMessage("Wassermonitor", "Verbinde mit „" + ssid + "“ …");
  if (!connectWifi(ssid, pass)) {
    startSetup("Verbindung zu „" + ssid + "“ fehlgeschlagen");
    return;
  }
  Serial.printf("WiFi connected, IP %s\n", WiFi.localIP().toString().c_str());

  configTzTime(TIMEZONE, "pool.ntp.org", "time.cloudflare.com");
  if (MDNS.begin(HOSTNAME)) MDNS.addService("http", "tcp", 80);
  webapp::begin();
  fetcher::begin();
  ui::showApp();
}

void loop() {
  if (setupMode)
    provisioning::loop();
  else
    webapp::loop();
  delay(2);
}
