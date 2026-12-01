#include "settings.h"

#include <ArduinoJson.h>
#include <LittleFS.h>
#include <Preferences.h>
#include <memory>

namespace settings {
namespace {

constexpr const char *NS_APP = "wm";
constexpr const char *KEY_CONFIG = "config";  // legacy location, moved to CONFIG_PATH
constexpr const char *KEY_LOCK = "lockUntil";
constexpr const char *NS_WIFI = "wifi";
constexpr int SCHEMA = 2;  // 2: critical limits + 24 h change thresholds

// NVS (20 KB) is too small for a full config (8 pages x 6 tiles, up to ~35 KB),
// so it lives on the large data partition of the partition scheme.
constexpr const char *FS_PARTITION = "ffat";
constexpr const char *CONFIG_PATH = "/config.json";
constexpr const char *CONFIG_TMP = "/config.tmp";
constexpr uint16_t DEFAULT_MAX_AGE_H = 24;  // for sources other than the defaults
bool fsReady = false;

SemaphoreHandle_t mutex;
AppConfig current;
uint32_t currentVersion = 1;
time_t lockUntilTs = 0;
time_t lockPersistedTs = 0;  // value last written to NVS

struct TypeName {
  SlotType type;
  const char *name;
};
constexpr TypeName TYPE_NAMES[] = {
    {SlotType::Empty, "empty"},
    {SlotType::Metric, "metric"},
    {SlotType::Clock, "clock"},
    {SlotType::LastFetch, "lastFetch"},
};

const char *typeName(SlotType t) {
  for (auto &tn : TYPE_NAMES)
    if (tn.type == t) return tn.name;
  return "empty";
}

bool parseType(const char *s, SlotType &out) {
  for (auto &tn : TYPE_NAMES)
    if (strcmp(tn.name, s) == 0) {
      out = tn.type;
      return true;
    }
  return false;
}

// Wasserportal parameters with limits for the Berlin Spree/Dahme:
// normal range, critical limits and 24 h change thresholds (yellow/red).
struct MetricDefault {
  const char *name, *unit, *code;
  float min, max, critMin, critMax;
  uint8_t decimals;
  bool deltaPercent;
  float riseWarn, riseCrit, fallWarn, fallCrit;
  uint16_t maxAgeHours;  // Wasserportal publishes most values within ~1 h
  float oldMin, oldMax;  // schema-1 defaults, for migrating untouched ranges
};
const MetricDefault METRICS[] = {
    // Warm water: algae, germs, little O2. A 4 °C jump is unnatural for a river.
    {"Temperatur", "°C", "owt", 0, 22, NAN, 25, 1, false, 2, 4, 2, 4, 6, 0, 25},
    // Spree normal ~600–1000. Rise: sewage/salt; fall: dilution after heavy rain.
    {"Leitfähigkeit", "µS/cm", "olf", 600, 1000, NAN, 1200, 0, true, 10, 20, 10, 15, 6, 400, 1200},
    // pH > 8.8 in summer = strong algae photosynthesis (bloom). Absolute change.
    {"pH-Wert", "", "oph", 7.0f, 8.5f, 6.5f, 8.8f, 2, false, 0.5f, 1.0f, 0.5f, 1.0f, 6, 6.5f, 8.5f},
    // Only a drop matters (organic load, e.g. after a combined sewer overflow).
    {"Sauerstoff gelöst", "mg/L", "oog", 6, 16, 4, NAN, 1, true, NAN, NAN, 30, 50, 6, 6, 14},
    // > 110 % = supersaturation from algae, not "good". Drop in %-points.
    // Published only once a day (values up to ~01:00), so up to ~1.5 days old.
    {"Sauerstoffsättigung", "%", "oos", 70, 110, 60, 130, 0, false, NAN, NAN, 20, 40, 36, 80, 120},
};

void applyDefaultLimits(Slot &s, const MetricDefault &m) {
  s.min = m.min;
  s.max = m.max;
  s.critMin = m.critMin;
  s.critMax = m.critMax;
  s.deltaPercent = m.deltaPercent;
  s.riseWarn = m.riseWarn;
  s.riseCrit = m.riseCrit;
  s.fallWarn = m.fallWarn;
  s.fallCrit = m.fallCrit;
  s.maxAgeHours = m.maxAgeHours;
}

const MetricDefault *defaultForUrl(const String &url) {
  int i = url.indexOf("thema=");
  if (i < 0 || url.indexOf("wasserportal.berlin.de") < 0) return nullptr;
  String code = url.substring(i + 6, i + 9);
  for (const MetricDefault &m : METRICS)
    if (code == m.code) return &m;
  return nullptr;
}

AppConfig defaults() {
  // {date-2} fetches the last ~2.5 days: enough for the 24 h comparison and
  // for sparse series (oxygen saturation) to still contain a valid value.
  static const char *URL =
      "https://wasserportal.berlin.de/station.php?anzeige=d&station=%d&thema=%s"
      "&sreihe=ew&smode=c&sdatum={date-2}";
  struct Station {
    int id;
    const char *title;
  };
  static const Station STATIONS[] = {
      {111, "Müggelspree · Rahnsdorf"},
      {211, "Dahme · Schmöckwitz"},
  };

  AppConfig c;
  for (const Station &st : STATIONS) {
    Page page;
    page.title = st.title;
    for (const MetricDefault &m : METRICS) {
      Slot s;
      s.type = SlotType::Metric;
      s.name = m.name;
      s.unit = m.unit;
      s.decimals = m.decimals;
      applyDefaultLimits(s, m);
      char url[200];
      snprintf(url, sizeof url, URL, st.id, m.code);
      s.url = url;
      page.slots.push_back(s);
    }
    Slot last;
    last.type = SlotType::LastFetch;
    page.slots.push_back(last);
    c.pages.push_back(page);
  }
  return c;
}

void setOptional(JsonObject o, const char *key, float v) {
  if (isfinite(v))
    o[key] = v;
  else
    o[key] = nullptr;
}

String toJson(const AppConfig &c) {
  JsonDocument doc;
  doc["schema"] = SCHEMA;
  doc["fetchMinutes"] = c.fetchMinutes;
  doc["theme"] = c.lightTheme ? "light" : "dark";
  JsonArray pages = doc["pages"].to<JsonArray>();
  for (const Page &p : c.pages) {
    JsonObject po = pages.add<JsonObject>();
    po["title"] = p.title;
    JsonArray slots = po["slots"].to<JsonArray>();
    for (const Slot &s : p.slots) {
      JsonObject so = slots.add<JsonObject>();
      so["type"] = typeName(s.type);
      if (s.type != SlotType::Metric) continue;
      so["name"] = s.name;
      so["unit"] = s.unit;
      so["url"] = s.url;
      so["min"] = s.min;
      so["max"] = s.max;
      setOptional(so, "critMin", s.critMin);
      setOptional(so, "critMax", s.critMax);
      so["decimals"] = s.decimals;
      so["deltaMode"] = s.deltaPercent ? "percent" : "absolute";
      setOptional(so, "riseWarn", s.riseWarn);
      setOptional(so, "riseCrit", s.riseCrit);
      setOptional(so, "fallWarn", s.fallWarn);
      setOptional(so, "fallCrit", s.fallCrit);
      so["maxAgeHours"] = s.maxAgeHours;
    }
  }
  String out;
  serializeJson(doc, out);
  return out;
}

// warn/crit are optional magnitudes; if both are set, warn must not exceed crit.
String checkThresholds(const Slot &s, float warn, float crit, const char *what) {
  if ((!isnan(warn) && !(warn > 0)) || (!isnan(crit) && !(crit > 0)))
    return String(what) + "-Schwellen müssen > 0 sein: " + s.name;
  if (!isnan(warn) && !isnan(crit) && warn > crit)
    return String(what) + ": gelb darf nicht größer als rot sein: " + s.name;
  return "";
}

String fromJson(const char *json, AppConfig &out) {
  JsonDocument doc;
  if (DeserializationError err = deserializeJson(doc, json))
    return String("Ungültiges JSON: ") + err.c_str();
  const bool migrate = (doc["schema"] | 1) < SCHEMA;

  AppConfig c;
  int minutes = doc["fetchMinutes"] | AppConfig().fetchMinutes;
  if (minutes < 1 || minutes > 1440) return "Abfrageintervall muss 1–1440 Minuten sein";
  c.fetchMinutes = minutes;

  const char *theme = doc["theme"] | "dark";
  if (strcmp(theme, "dark") != 0 && strcmp(theme, "light") != 0) return "Darstellung muss dark oder light sein";
  c.lightTheme = strcmp(theme, "light") == 0;

  JsonArrayConst pages = doc["pages"];
  if (pages.size() == 0) return "Mindestens eine Seite ist nötig";
  if (pages.size() > MAX_PAGES) return "Maximal " + String(MAX_PAGES) + " Seiten";

  for (JsonObjectConst po : pages) {
    Page page;
    page.title = po["title"] | "";
    if (page.title.length() > 40) return "Seitentitel zu lang (max. 40 Zeichen)";
    JsonArrayConst slots = po["slots"];
    if (slots.size() > SLOTS_PER_PAGE)
      return "Maximal " + String(SLOTS_PER_PAGE) + " Kacheln pro Seite";

    for (JsonObjectConst so : slots) {
      Slot s;
      if (!parseType(so["type"] | "", s.type)) return "Unbekannter Kacheltyp";
      if (s.type == SlotType::Metric) {
        s.name = so["name"] | "";
        s.unit = so["unit"] | "";
        s.url = so["url"] | "";
        s.min = so["min"] | NAN;
        s.max = so["max"] | NAN;
        s.critMin = so["critMin"] | NAN;
        s.critMax = so["critMax"] | NAN;
        int decimals = so["decimals"] | 1;
        const char *mode = so["deltaMode"] | "absolute";
        s.deltaPercent = strcmp(mode, "percent") == 0;
        s.riseWarn = so["riseWarn"] | NAN;
        s.riseCrit = so["riseCrit"] | NAN;
        s.fallWarn = so["fallWarn"] | NAN;
        s.fallCrit = so["fallCrit"] | NAN;
        const MetricDefault *known = defaultForUrl(s.url);
        int maxAge = so["maxAgeHours"] | (known ? known->maxAgeHours : DEFAULT_MAX_AGE_H);

        if (migrate) {  // configs saved before critical limits / 24 h change
          if (const MetricDefault *m = known) {
            const bool untouched = s.min == m->oldMin && s.max == m->oldMax;
            float keepMin = s.min, keepMax = s.max;
            applyDefaultLimits(s, *m);
            if (!untouched) {  // user-edited range: keep it, add limits only where valid
              s.min = keepMin;
              s.max = keepMax;
              if (!(s.critMin < s.min)) s.critMin = NAN;
              if (!(s.critMax > s.max)) s.critMax = NAN;
            }
          }
        }

        if (s.name.isEmpty() || s.name.length() > 32) return "Name fehlt oder zu lang (max. 32)";
        if (s.unit.length() > 12) return "Einheit zu lang (max. 12): " + s.name;
        if (!(s.url.startsWith("http://") || s.url.startsWith("https://")) || s.url.length() > 512)
          return "URL muss mit http:// oder https:// beginnen (max. 512): " + s.name;
        if (!isfinite(s.min) || !isfinite(s.max) || s.min >= s.max)
          return "Bereich ungültig (min < max): " + s.name;
        if (!isnan(s.critMin) && !(s.critMin < s.min)) return "Kritisch-unten muss unter min liegen: " + s.name;
        if (!isnan(s.critMax) && !(s.critMax > s.max)) return "Kritisch-oben muss über max liegen: " + s.name;
        if (decimals < 0 || decimals > 3) return "Nachkommastellen 0–3: " + s.name;
        s.decimals = decimals;
        if (maxAge < 1 || maxAge > 168) return "Max. Alter 1–168 Stunden: " + s.name;
        s.maxAgeHours = maxAge;
        String err = checkThresholds(s, s.riseWarn, s.riseCrit, "Anstieg");
        if (err.isEmpty()) err = checkThresholds(s, s.fallWarn, s.fallCrit, "Abfall");
        if (!err.isEmpty()) return err;
      }
      page.slots.push_back(s);
    }
    c.pages.push_back(page);
  }
  out = c;
  return "";
}

// Written to a temporary file and renamed: LittleFS replaces atomically, so a
// power cut leaves either the old or the new config, never a partial one.
bool storeConfig(const String &json) {
  if (!fsReady) return false;
  File f = LittleFS.open(CONFIG_TMP, "w");
  if (!f) return false;
  const size_t written = f.print(json);
  f.close();
  if (written != json.length()) return false;
  f = LittleFS.open(CONFIG_TMP, "r");  // close() reports no errors; check what landed
  const bool complete = f && f.size() == json.length();
  f.close();
  return complete && LittleFS.rename(CONFIG_TMP, CONFIG_PATH);
}

String readConfigFile() {
  if (!fsReady || !LittleFS.exists(CONFIG_PATH)) return "";
  File f = LittleFS.open(CONFIG_PATH, "r");
  if (!f) return "";
  String s = f.readString();
  f.close();
  return s;
}

}  // namespace

void begin() {
  mutex = xSemaphoreCreateMutex();
  // Formats the partition on first use (takes a few seconds once).
  fsReady = LittleFS.begin(true, "/littlefs", 2, FS_PARTITION);
  if (!fsReady) Serial.println("[settings] LittleFS mount failed, config cannot be saved");

  Preferences prefs;
  prefs.begin(NS_APP, false);
  lockUntilTs = lockPersistedTs = static_cast<time_t>(prefs.getULong64(KEY_LOCK, 0));
  String stored = readConfigFile();
  bool fromNvs = false;
  if (stored.isEmpty()) {  // firmware before the move to LittleFS
    const size_t len = prefs.getBytesLength(KEY_CONFIG);
    if (len > 0) {
      std::unique_ptr<char[]> buf(new char[len + 1]);
      prefs.getBytes(KEY_CONFIG, buf.get(), len);
      buf[len] = '\0';
      stored = buf.get();
      fromNvs = true;
    }
  }
  prefs.end();

  AppConfig c = defaults();
  bool rewrite = false;
  if (!stored.isEmpty()) {
    JsonDocument probe;
    const bool oldSchema = !deserializeJson(probe, stored) && (probe["schema"] | 1) < SCHEMA;
    String err = fromJson(stored.c_str(), c);
    if (err.isEmpty()) {
      rewrite = oldSchema || fromNvs;
    } else {
      Serial.printf("[settings] stored config invalid (%s), using defaults\n", err.c_str());
      c = defaults();
    }
  }
  current = c;
  // Persist once so the migration is not repeated.
  if (rewrite && storeConfig(toJson(c))) {
    if (fromNvs) {
      prefs.begin(NS_APP, false);
      prefs.remove(KEY_CONFIG);
      prefs.end();
    }
    Serial.println("[settings] config migrated");
  }
}

AppConfig config(uint32_t *version) {
  xSemaphoreTake(mutex, portMAX_DELAY);
  AppConfig c = current;
  if (version) *version = currentVersion;
  xSemaphoreGive(mutex);
  return c;
}

uint32_t version() {
  xSemaphoreTake(mutex, portMAX_DELAY);
  uint32_t v = currentVersion;
  xSemaphoreGive(mutex);
  return v;
}

String configJson() { return toJson(config()); }

String setConfigJson(const String &json) {
  AppConfig c;
  String err = fromJson(json.c_str(), c);
  if (!err.isEmpty()) return err;
  if (!storeConfig(toJson(c))) return "Speichern im Flash fehlgeschlagen";

  xSemaphoreTake(mutex, portMAX_DELAY);
  current = c;
  currentVersion++;
  xSemaphoreGive(mutex);
  return "";
}

String resetConfig() {
  AppConfig c = defaults();
  c.lightTheme = config().lightTheme;  // display preference, not a measurement default
  if (!storeConfig(toJson(c))) return "Speichern im Flash fehlgeschlagen";
  xSemaphoreTake(mutex, portMAX_DELAY);
  current = c;
  currentVersion++;
  xSemaphoreGive(mutex);
  return "";
}

bool loadWifi(String &ssid, String &pass) {
  Preferences prefs;
  prefs.begin(NS_WIFI, false);
  ssid = prefs.getString("ssid", "");
  pass = prefs.getString("pass", "");
  prefs.end();
  return !ssid.isEmpty();
}

bool saveWifi(const String &ssid, const String &pass) {
  Preferences prefs;
  prefs.begin(NS_WIFI, false);
  bool ok = prefs.putString("ssid", ssid) == ssid.length() &&
            prefs.putString("pass", pass) == pass.length();
  prefs.end();
  return ok;
}

void clearWifi() {
  Preferences prefs;
  prefs.begin(NS_WIFI, false);
  prefs.clear();
  prefs.end();
}

void noteCritical(time_t now) {
  const time_t until = now + LOCK_HOLD_S;
  xSemaphoreTake(mutex, portMAX_DELAY);
  if (until > lockUntilTs) lockUntilTs = until;
  // Flash writes briefly stall the display, so persist with 1 h headroom and
  // only write again once that is used up: after a reboot the lock lasts at
  // most 1 h longer than needed, never shorter.
  const bool persist = until > lockPersistedTs;
  if (persist) lockPersistedTs = until + 3600;
  const time_t toStore = lockPersistedTs;
  xSemaphoreGive(mutex);
  if (!persist) return;
  Preferences prefs;
  prefs.begin(NS_APP, false);
  prefs.putULong64(KEY_LOCK, static_cast<uint64_t>(toStore));
  prefs.end();
}

time_t lockUntil() {
  xSemaphoreTake(mutex, portMAX_DELAY);
  time_t t = lockUntilTs;
  xSemaphoreGive(mutex);
  return t;
}

}  // namespace settings
