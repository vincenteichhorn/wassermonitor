// Background data fetching. One FreeRTOS task walks all metric tiles every
// `fetchMinutes`; HTTP(S) requests are serialised so only one TLS session
// (the big RAM consumer) exists at a time.
#pragma once

#include <Arduino.h>
#include <vector>

struct Reading {
  enum class State : uint8_t { Pending, Ok, NoData, Error };
  State state = State::Pending;
  float value = NAN;
  time_t sampledAt = 0;  // timestamp of the measurement (from the data)
  float prev = NAN;      // value ~24 h before sampledAt (same time of day), NAN if none
  time_t prevAt = 0;
  String error;          // set on failure; with state Ok it marks a stale value
};

// One fetch attempt, kept in a small ring buffer for the web app's log.
struct LogEntry {
  time_t at = 0;
  String source;  // "Seite/Name" or "Test"
  String url;     // resolved URL
  bool ok = false;
  String detail;  // value or error incl. TLS error text
  uint32_t ms = 0;
  uint32_t heapFree = 0;   // internal RAM before the request
  uint32_t heapBlock = 0;  // largest free internal block before the request
};

struct FetchStatus {
  uint32_t configVersion = 0;     // settings version the readings belong to
  std::vector<Reading> readings;  // index = page * SLOTS_PER_PAGE + slot
  time_t lastCycle = 0;           // end of the last complete cycle
  time_t nextCycle = 0;
  bool running = false;
};

namespace fetcher {

void begin();
uint32_t version();    // increments whenever FetchStatus changes
FetchStatus status();  // snapshot copy
void refreshNow();     // start a new cycle (also picks up config changes)

// Expands placeholders: {date}, {date-2}, {date+1h}, {date-30m:%Y-%m-%dT%H:%M}
// Offset units d (default), h, m. Default format %d.%m.%Y (strftime).
String resolveUrl(const String &tmpl, time_t now);

// Blocking single fetch, shares the HTTP lock with the background task.
// Every call is recorded in the log under `source`.
Reading fetchOnce(const String &url, const String &source);

std::vector<LogEntry> log();  // newest first

}  // namespace fetcher
