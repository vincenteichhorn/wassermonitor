#include "fetcher.h"

#include <HTTPClient.h>
#include <NetworkClientSecure.h>
#include <WiFi.h>

#include "settings.h"

namespace fetcher {
namespace {

SemaphoreHandle_t stateMutex;
SemaphoreHandle_t httpMutex;
TaskHandle_t task;
FetchStatus state;
uint32_t stateVersion = 0;

constexpr size_t LOG_SIZE = 40;
std::vector<LogEntry> logRing;  // guarded by stateMutex
size_t logNext = 0;

void addLog(const LogEntry &e) {
  Serial.printf("[fetch] %s: %s %s (%lu ms, heap %lu/%lu)\n", e.source.c_str(), e.ok ? "ok" : "FAIL",
                e.detail.c_str(), (unsigned long)e.ms, (unsigned long)e.heapFree, (unsigned long)e.heapBlock);
  xSemaphoreTake(stateMutex, portMAX_DELAY);
  if (logRing.size() < LOG_SIZE)
    logRing.push_back(e);
  else
    logRing[logNext] = e;
  logNext = (logNext + 1) % LOG_SIZE;
  xSemaphoreGive(stateMutex);
}

bool timeValid() { return time(nullptr) > 1700000000; }

// Parses "1.234,5" / "7,63" / "5.4" / "-777" with surrounding quotes/spaces.
float parseNumber(const char *s) {
  char buf[32];
  size_t n = 0;
  bool comma = strchr(s, ',') != nullptr;
  for (; *s && n < sizeof(buf) - 1; s++) {
    char c = *s;
    if (c == '"' || c == ' ') continue;
    if (comma && c == '.') continue;  // thousands separator
    buf[n++] = (c == ',') ? '.' : c;
  }
  buf[n] = '\0';
  if (n == 0) return NAN;
  char *end;
  float v = strtof(buf, &end);
  return (*end == '\0') ? v : NAN;
}

// Days since 1970-01-01 for a proleptic Gregorian date (H. Hinnant's algorithm).
long daysFromCivil(int y, int m, int d) {
  y -= m <= 2;
  const long era = (y >= 0 ? y : y - 399) / 400;
  const long yoe = y - era * 400;
  const long doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  const long doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + doe - 719468;
}

// "dd.mm.yyyy hh:mm" or "dd.mm.yyyy", optionally quoted.
// The Wasserportal reports MEZ (UTC+1) all year round, without summer time:
// its data has rows for 02:00–02:45 on the March switch day and no repeated
// hour in October. So interpret as fixed UTC+1; display converts to local.
bool parseTimestamp(const char *s, time_t &out) {
  constexpr long SOURCE_UTC_OFFSET_S = 3600;
  while (*s == '"' || *s == ' ') s++;
  int day, month, year, hour = 0, minute = 0;
  int matched = sscanf(s, "%d.%d.%d %d:%d", &day, &month, &year, &hour, &minute);
  if (matched != 3 && matched != 5) return false;
  if (month < 1 || month > 12 || day < 1 || day > 31 || hour > 23 || minute > 59) return false;
  out = daysFromCivil(year, month, day) * 86400L + hour * 3600L + minute * 60L - SOURCE_UTC_OFFSET_S;
  return out > 0;
}

// Streams a ';'-separated "timestamp;value;..." CSV and keeps the last row
// with a valid value. Rows equal to the header's "Fehlwerte: X" are skipped.
// Write-only Stream because HTTPClient::writeToStream() requires one.
class LastValueParser : public Stream {
 public:
  int available() override { return 0; }
  int read() override { return -1; }
  int peek() override { return -1; }

  bool found = false;
  bool html = false;
  char firstLine[64] = "";  // start of the response, for error messages
  float value = NAN;
  time_t sampledAt = 0;
  float prev = NAN;  // valid value closest to sampledAt - 24 h (within ±2 h)
  time_t prevAt = 0;

  size_t write(uint8_t c) override {
    if (++total_ > MAX_BYTES) return 0;  // aborts writeToStream()
    if (c == '\r') return 1;
    if (c == '\n') {
      endLine();
      return 1;
    }
    if (len_ < sizeof(line_) - 1)
      line_[len_++] = static_cast<char>(c);
    else
      overflow_ = true;
    return 1;
  }

  size_t write(const uint8_t *buf, size_t size) override {
    for (size_t i = 0; i < size; i++)
      if (!write(buf[i])) return i;
    return size;
  }

  void finish() {
    if (len_ > 0) endLine();
    if (!found) return;
    // Same time of day yesterday (not min/max of 24 h): O2, pH and temperature
    // follow a natural daily cycle.
    const time_t target = sampledAt - 24 * 3600;
    time_t bestDiff = 2 * 3600 + 1;
    for (const Row &row : rows_) {
      const time_t diff = row.ts > target ? row.ts - target : target - row.ts;
      if (diff < bestDiff) {
        bestDiff = diff;
        prev = row.value;
        prevAt = row.ts;
      }
    }
  }

 private:
  struct Row {
    time_t ts;
    float value;
  };
  static constexpr size_t MAX_BYTES = 512 * 1024;
  static constexpr size_t MAX_ROWS = 2000;  // ~20 days of 15-min values (32 KB, PSRAM)
  std::vector<Row> rows_;
  char line_[256];
  size_t len_ = 0;
  size_t total_ = 0;
  bool overflow_ = false;
  bool first_ = true;
  float missing_ = NAN;

  void endLine() {
    line_[len_] = '\0';
    if (!overflow_) handleLine(line_);
    len_ = 0;
    overflow_ = false;
  }

  void handleLine(char *line) {
    if (first_) {
      first_ = false;
      strlcpy(firstLine, line, sizeof firstLine);
      if (line[0] == '<') html = true;
    }
    if (html) return;
    if (const char *m = strstr(line, "Fehlwerte:")) {
      char *end = const_cast<char *>(strchr(m, ';'));
      if (end) *end = '\0';
      missing_ = parseNumber(m + strlen("Fehlwerte:"));
      return;  // header line
    }
    char *sep = strchr(line, ';');
    if (!sep) return;
    *sep = '\0';
    char *valueStr = sep + 1;
    if (char *next = strchr(valueStr, ';')) *next = '\0';

    time_t ts;
    if (!parseTimestamp(line, ts)) return;
    float v = parseNumber(valueStr);
    if (isnan(v)) return;
    if (!isnan(missing_) && fabsf(v - missing_) < 1e-4f) return;
    found = true;
    value = v;
    sampledAt = ts;
    if (rows_.size() == MAX_ROWS) {
      // Long series: only the rows around 24 h before the newest one matter
      // (rows are chronological), so drop everything older than 26 h.
      const time_t keepFrom = ts - 26 * 3600;
      auto firstKept = rows_.begin();
      while (firstKept != rows_.end() && firstKept->ts < keepFrom) ++firstKept;
      if (firstKept == rows_.begin()) ++firstKept;  // denser than MAX_ROWS per 26 h
      rows_.erase(rows_.begin(), firstKept);
    }
    rows_.push_back({ts, v});
  }
};

bool expandDate(const String &token, time_t now, String &out) {
  if (!token.startsWith("date")) return false;
  String rest = token.substring(4);
  String format = "%d.%m.%Y";
  int colon = rest.indexOf(':');
  if (colon >= 0) {
    format = rest.substring(colon + 1);
    rest = rest.substring(0, colon);
  }

  time_t offset = 0;
  if (!rest.isEmpty()) {
    char sign = rest[0];
    if (sign != '+' && sign != '-') return false;
    String num = rest.substring(1);
    long unit = 86400;
    if (!num.isEmpty() && isalpha(static_cast<unsigned char>(num[num.length() - 1]))) {
      char u = num[num.length() - 1];
      unit = (u == 'd') ? 86400 : (u == 'h') ? 3600 : (u == 'm') ? 60 : 0;
      if (unit == 0) return false;
      num.remove(num.length() - 1);
    }
    if (num.isEmpty() || num.length() > 6) return false;
    for (size_t i = 0; i < num.length(); i++)
      if (!isdigit(static_cast<unsigned char>(num[i]))) return false;
    offset = static_cast<time_t>(num.toInt()) * unit * (sign == '-' ? -1 : 1);
  }

  time_t t = now + offset;
  struct tm tm;
  localtime_r(&t, &tm);
  char buf[64];
  if (strftime(buf, sizeof buf, format.c_str(), &tm) == 0) return false;
  out = buf;
  return true;
}

void appendEncoded(String &out, const String &value) {
  static const char HEX_DIGITS[] = "0123456789ABCDEF";
  for (size_t i = 0; i < value.length(); i++) {
    unsigned char c = value[i];
    if (isalnum(c) || strchr("-._~:", c)) {
      out += static_cast<char>(c);
    } else {
      out += '%';
      out += HEX_DIGITS[c >> 4];
      out += HEX_DIGITS[c & 0x0F];
    }
  }
}

template <typename F>
void updateState(F &&fn) {
  xSemaphoreTake(stateMutex, portMAX_DELAY);
  fn(state);
  stateVersion++;
  xSemaphoreGive(stateMutex);
}

void runCycle() {
  uint32_t cfgVersion;
  const AppConfig cfg = settings::config(&cfgVersion);

  updateState([&](FetchStatus &s) {
    if (s.configVersion != cfgVersion) {
      s.configVersion = cfgVersion;
      s.readings.assign(cfg.pages.size() * settings::SLOTS_PER_PAGE, Reading{});
    }
    s.running = true;
  });

  bool aborted = false;
  for (size_t p = 0; p < cfg.pages.size() && !aborted; p++) {
    for (size_t i = 0; i < cfg.pages[p].slots.size(); i++) {
      const Slot &slot = cfg.pages[p].slots[i];
      if (slot.type != SlotType::Metric) continue;
      if (settings::version() != cfgVersion) {
        aborted = true;  // config changed mid-cycle, start over
        break;
      }
      Reading r = fetchOnce(resolveUrl(slot.url, time(nullptr)), cfg.pages[p].title + " / " + slot.name);

      const size_t idx = p * settings::SLOTS_PER_PAGE + i;
      updateState([&](FetchStatus &s) {
        if (s.configVersion != cfgVersion || idx >= s.readings.size()) return;
        Reading &prev = s.readings[idx];
        if (r.state != Reading::State::Ok && prev.state == Reading::State::Ok) {
          prev.error = r.error;  // keep last good value, mark as stale
        } else {
          prev = r;
        }
      });
      vTaskDelay(pdMS_TO_TICKS(100));
    }
  }

  const time_t now = time(nullptr);
  updateState([&](FetchStatus &s) {
    s.running = false;
    if (!aborted) s.lastCycle = now;
    s.nextCycle = aborted ? now : now + cfg.fetchMinutes * 60;
  });
  if (aborted) return;
  // Not pdMS_TO_TICKS(): it multiplies in 32 bit and overflows above ~71 min.
  ulTaskNotifyTake(pdTRUE, static_cast<TickType_t>(cfg.fetchMinutes) * 60 * configTICK_RATE_HZ);
}

void taskMain(void *) {
  for (;;) {
    // Placeholders need the real date; requests need WiFi.
    while (!timeValid() || WiFi.status() != WL_CONNECTED) {
      ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(1000));
    }
    runCycle();
  }
}

}  // namespace

void begin() {
  stateMutex = xSemaphoreCreateMutex();
  httpMutex = xSemaphoreCreateMutex();
  // Core 0 next to the WiFi stack; LVGL renders on core 1.
  xTaskCreatePinnedToCore(taskMain, "fetcher", 12 * 1024, nullptr, 1, &task, 0);
}

uint32_t version() {
  xSemaphoreTake(stateMutex, portMAX_DELAY);
  uint32_t v = stateVersion;
  xSemaphoreGive(stateMutex);
  return v;
}

FetchStatus status() {
  xSemaphoreTake(stateMutex, portMAX_DELAY);
  FetchStatus s = state;
  xSemaphoreGive(stateMutex);
  return s;
}

void refreshNow() {
  if (task) xTaskNotifyGive(task);
}

String resolveUrl(const String &tmpl, time_t now) {
  String out;
  out.reserve(tmpl.length() + 16);
  size_t i = 0;
  while (i < tmpl.length()) {
    if (tmpl[i] == '{') {
      int close = tmpl.indexOf('}', i);
      String value;
      if (close > 0 && expandDate(tmpl.substring(i + 1, close), now, value)) {
        appendEncoded(out, value);
        i = close + 1;
        continue;
      }
    }
    out += tmpl[i++];
  }
  return out;
}

Reading fetchOnce(const String &url, const String &source) {
  Reading r;
  r.state = Reading::State::Error;
  LogEntry entry;
  entry.at = time(nullptr);
  entry.source = source;
  entry.url = url;
  if (WiFi.status() != WL_CONNECTED) {
    r.error = "Kein WLAN";
    entry.detail = r.error;
    addLog(entry);
    return r;
  }

  xSemaphoreTake(httpMutex, portMAX_DELAY);
  const uint32_t startMs = millis();
  entry.heapFree = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  entry.heapBlock = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  String tlsError;
  {
    const bool https = url.startsWith("https://");
    NetworkClientSecure secure;
    NetworkClient plain;
    if (https) secure.useBuiltinCACertBundle();
    NetworkClient &client = https ? static_cast<NetworkClient &>(secure) : plain;

    HTTPClient http;
    http.setConnectTimeout(8000);
    http.setTimeout(15000);
    http.setUserAgent("Wassermonitor/1.0 (ESP32)");
    http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
    // HTTP/1.0 = no chunked transfer encoding. HTTPClient reads chunk headers
    // with Stream::timedRead(), which busy-polls without yielding; a slow
    // server then starves the idle task and trips the task watchdog.
    http.useHTTP10(true);

    if (!http.begin(client, url)) {
      r.error = "Ungültige URL";
    } else {
      int code = http.GET();
      if (code != HTTP_CODE_OK) {
        r.error = code < 0 ? HTTPClient::errorToString(code) : "HTTP " + String(code);
        char buf[100];
        if (https && secure.lastError(buf, sizeof buf) != 0) tlsError = buf;
      } else {
        LastValueParser parser;
        int n = http.writeToStream(&parser);
        parser.finish();
        if (n < 0) {
          r.error = "Lesefehler: " + HTTPClient::errorToString(n);
        } else if (parser.html) {
          r.error = String("Antwort ist keine CSV: ") + parser.firstLine;
        } else if (!parser.found) {
          r.state = Reading::State::NoData;
          r.error = "Keine gültigen Werte";
        } else {
          r.state = Reading::State::Ok;
          r.value = parser.value;
          r.sampledAt = parser.sampledAt;
          r.prev = parser.prev;
          r.prevAt = parser.prevAt;
        }
      }
      http.end();
    }
  }
  entry.ms = millis() - startMs;
  xSemaphoreGive(httpMutex);

  entry.ok = r.state == Reading::State::Ok;
  if (entry.ok) {
    char buf[80];
    struct tm tm;
    localtime_r(&r.sampledAt, &tm);
    char ts[20];
    strftime(ts, sizeof ts, "%d.%m. %H:%M", &tm);
    int n = snprintf(buf, sizeof buf, "%g (gemessen %s", r.value, ts);
    if (!isnan(r.prev)) n += snprintf(buf + n, sizeof buf - n, ", vor 24 h %g", r.prev);
    snprintf(buf + n, sizeof buf - n, ")");
    entry.detail = buf;
  } else {
    entry.detail = tlsError.isEmpty() ? r.error : r.error + " – TLS: " + tlsError;
  }
  addLog(entry);
  return r;
}

std::vector<LogEntry> log() {
  xSemaphoreTake(stateMutex, portMAX_DELAY);
  std::vector<LogEntry> out;
  out.reserve(logRing.size());
  for (size_t i = 0; i < logRing.size(); i++)
    out.push_back(logRing[(logNext + logRing.size() - 1 - i) % logRing.size()]);
  xSemaphoreGive(stateMutex);
  return out;
}

}  // namespace fetcher
