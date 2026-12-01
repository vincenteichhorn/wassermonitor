// Persistent settings: WiFi credentials, the monitor configuration (pages of
// metric/placeholder tiles) and the extraction lock. Thread-safe. WiFi and lock
// live in NVS, the config (up to ~35 KB) as a file on the LittleFS partition.
#pragma once

#include <Arduino.h>
#include <vector>

enum class SlotType : uint8_t { Empty, Metric, Clock, LastFetch };

// Optional limits/thresholds are NAN when not set (JSON: null).
struct Slot {
  SlotType type = SlotType::Empty;
  // Metric only:
  String name;
  String unit;
  String url;            // URL template, placeholders see fetcher::resolveUrl()
  float min = 0;         // normal range [min, max]; outside = warning
  float max = 0;
  float critMin = NAN;   // below = critical
  float critMax = NAN;   // above = critical
  uint8_t decimals = 1;
  // Change vs. the value 24 h earlier (same time of day, because of the daily
  // cycle). Magnitudes, in % of the old value or absolute (unit / %-points).
  bool deltaPercent = false;
  float riseWarn = NAN, riseCrit = NAN;
  float fallWarn = NAN, fallCrit = NAN;
  // Older measurements count as "no current data" (not assessed). Depends on
  // how often the source publishes, e.g. the Wasserportal's oxygen saturation
  // only once a day.
  uint16_t maxAgeHours = 24;
};

struct Page {
  String title;
  std::vector<Slot> slots;  // at most SLOTS_PER_PAGE, missing ones stay empty
};

struct AppConfig {
  std::vector<Page> pages;
  uint16_t fetchMinutes = 10;
  bool lightTheme = false;  // JSON "theme": "dark" | "light"
};

namespace settings {

constexpr size_t SLOTS_PER_PAGE = 6;
constexpr size_t MAX_PAGES = 8;
constexpr time_t LOCK_HOLD_S = 48 * 3600;  // extraction stays locked after a critical value

void begin();

// Snapshot copy. `version` (optional) receives the matching version number,
// read under the same lock so config and version always belong together.
AppConfig config(uint32_t *version = nullptr);
uint32_t version();   // increments on every successful change
String configJson();
// Validates, persists and applies. Returns "" on success, else a message.
String setConfigJson(const String &json);
// Restores the default pages/endpoints/limits (keeps the theme). "" on success.
String resetConfig();

bool loadWifi(String &ssid, String &pass);
bool saveWifi(const String &ssid, const String &pass);
void clearWifi();

// Extraction lock: a critical value at `now` locks until now + LOCK_HOLD_S.
// Persisted (survives reboots), written at most about once per hour.
void noteCritical(time_t now);
time_t lockUntil();

}  // namespace settings
