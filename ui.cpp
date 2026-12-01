#include "ui.h"

#include <WiFi.h>
#include <esp_random.h>
#include <lvgl.h>
#include <vector>

#include "display.h"
#include "fetcher.h"
#include "settings.h"

extern "C" const unsigned char montserrat_medium_ttf[];
extern "C" const size_t montserrat_medium_ttf_size;

namespace ui {
namespace {

// ---------------------------------------------------------------- style ----

// Flat, fully opaque surfaces only: no gradients, alpha blending or large
// masks. A full redraw still costs ~100 ms on this board (flash/PSRAM bus is
// shared with the display scan-out), so the UI avoids animating large areas.
struct Palette {
  uint32_t bg, card, track, range, text, muted, faint, accent, ok, warn, danger, divider, qrLight, qrDark;
};
// Accent/status colours from the Material palette (dark: *.light, light: *.main),
// shared with the web app (webapp_html.h). `range` = success at ~35 % on the card.
constexpr Palette DARK = {0x0B1A24, 0x13262F, 0x22353E, 0x27563A, 0xEEF6F7, 0x8DB2BF, 0x5D8291,
                          0x42A5F5, 0x4CAF50, 0xFF9800, 0xEF5350, 0x3E5A66, 0xEEF6F7, 0x0B1A24};
constexpr Palette LIGHT = {0xEEF2F4, 0xFFFFFF, 0xDCE5E9, 0xC0E3C2, 0x10242E, 0x4F6B77, 0x8BA2AC,
                           0x1976D2, 0x2E7D32, 0xED6C02, 0xD32F2F, 0xB4C4CB, 0xFFFFFF, 0x10242E};
const Palette *P = &DARK;

void applyTheme(bool light) { P = light ? &LIGHT : &DARK; }

constexpr int SCREEN_W = 800;
constexpr int CARD_W = 240, CARD_H = 150, GAP = 12, MARGIN = 28;
constexpr int PAGES_Y = 104, PAGES_H = 340;
constexpr int BAR_X = 16, BAR_Y = 100, BAR_W = CARD_W - 32;

lv_color_t c(uint32_t hex) { return lv_color_hex(hex); }

struct Fonts {
  lv_font_t *title = nullptr, *value = nullptr, *text = nullptr, *small = nullptr;
} F;

lv_font_t *makeFont(int px, const lv_font_t *fallback) {
  // No kerning: avoids a kerning-table lookup per character pair on every draw.
  lv_font_t *f = lv_tiny_ttf_create_data_ex(montserrat_medium_ttf, montserrat_medium_ttf_size, px,
                                            LV_FONT_KERNING_NONE, 256);
  f->fallback = fallback;  // built-in fonts provide the LV_SYMBOL_* icons
  return f;
}

void ensureFonts() {
  if (F.title) return;
  F.title = makeFont(34, nullptr);
  F.value = makeFont(44, nullptr);
  F.text = makeFont(20, &lv_font_montserrat_20);
  F.small = makeFont(15, &lv_font_montserrat_16);
}

lv_obj_t *label(lv_obj_t *parent, const lv_font_t *font, uint32_t color, const char *text = "") {
  lv_obj_t *l = lv_label_create(parent);
  lv_obj_set_style_text_font(l, font, 0);
  lv_obj_set_style_text_color(l, c(color), 0);
  lv_label_set_text(l, text);
  return l;
}

// Avoids invalidating (= redrawing) labels whose text did not change.
void setText(lv_obj_t *l, const char *text) {
  if (strcmp(lv_label_get_text(l), text) != 0) lv_label_set_text(l, text);
}

void setColor(lv_obj_t *l, uint32_t color) { lv_obj_set_style_text_color(l, c(color), 0); }

lv_obj_t *plainObj(lv_obj_t *parent) {
  lv_obj_t *o = lv_obj_create(parent);
  lv_obj_remove_style_all(o);
  lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);  // presses go to the screen (gestures)
  return o;
}

lv_obj_t *newScreen() {
  lv_obj_t *scr = lv_obj_create(nullptr);
  lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_style_bg_color(scr, c(P->bg), 0);
  lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
  return scr;
}

// Instant switch; a fade would blend every pixel of two screens per frame.
void loadScreen(lv_obj_t *scr) { lv_screen_load_anim(scr, LV_SCR_LOAD_ANIM_NONE, 0, 0, true); }

String formatNumber(float v, int decimals) {
  char buf[24];
  snprintf(buf, sizeof buf, "%.*f", decimals, v);
  for (char *p = buf; *p; p++)
    if (*p == '.') *p = ',';
  return buf;
}

String formatTime(time_t t, const char *fmt) {
  struct tm tm;
  localtime_r(&t, &tm);
  char buf[32];
  strftime(buf, sizeof buf, fmt, &tm);
  return buf;
}

bool timeValid() { return time(nullptr) > 1700000000; }

// ------------------------------------------------------------- greetings ----

const char *const GREET_MORNING[] = {"Moin!", "Morgen!", "Na, wach?", "Früh dran!", "Guten Morgen!"};
const char *const GREET_DAY[] = {"Hey!", "Na?", "Mahlzeit!", "Hallo!"};
const char *const GREET_EVENING[] = {"N'Abend!", "Feierabend?", "Hey!", "Abend!"};
const char *const GREET_NIGHT[] = {"Noch wach?", "Nachteule?", "Psst!", "Nachtschicht?", "Gute Nacht!"};

template <size_t N>
const char *pick(const char *const (&list)[N], const char *previous) {
  const char *g;
  do g = list[esp_random() % N];
  while (g == previous);
  return g;
}

const char *randomGreeting(time_t now, const char *previous) {
  if (!timeValid()) return "Willkommen!";
  struct tm tm;
  localtime_r(&now, &tm);
  const int h = tm.tm_hour;
  if (h >= 5 && h < 11) return pick(GREET_MORNING, previous);
  if (h >= 11 && h < 17) return pick(GREET_DAY, previous);
  if (h >= 17 && h < 22) return pick(GREET_EVENING, previous);
  return pick(GREET_NIGHT, previous);
}

// ------------------------------------------------------------ evaluation ----

enum class Level { Unknown, Ok, Low, High, CritLow, CritHigh };

// Only current values are assessed. An older one (source not updated, sensor
// down) is still shown, but counts as "no current data", never as "fine".
bool isCurrent(const Slot &s, const Reading *r, time_t now) {
  return r && r->state == Reading::State::Ok && timeValid() &&
         now - r->sampledAt <= static_cast<time_t>(s.maxAgeHours) * 3600;
}

// Absolute value: normal range = ok, outside = warning, beyond the optional
// critical limits = critical.
Level evaluate(const Slot &s, const Reading &r) {
  if (r.state != Reading::State::Ok) return Level::Unknown;
  if (!isnan(s.critMin) && r.value < s.critMin) return Level::CritLow;
  if (!isnan(s.critMax) && r.value > s.critMax) return Level::CritHigh;
  if (r.value < s.min) return Level::Low;
  if (r.value > s.max) return Level::High;
  return Level::Ok;
}

// Change vs. the value 24 h earlier: absolute or in % of the old value.
float delta(const Slot &s, const Reading &r) {
  if (r.state != Reading::State::Ok || isnan(r.prev)) return NAN;
  if (!s.deltaPercent) return r.value - r.prev;
  if (r.prev == 0) return NAN;
  return (r.value - r.prev) / fabsf(r.prev) * 100;
}

// Rise and fall have separate (optional) thresholds, e.g. oxygen: fall only.
Level evaluateDelta(const Slot &s, const Reading &r) {
  const float d = delta(s, r);
  if (isnan(d)) return Level::Unknown;
  if (d > 0) {
    if (!isnan(s.riseCrit) && d > s.riseCrit) return Level::CritHigh;
    if (!isnan(s.riseWarn) && d > s.riseWarn) return Level::High;
  } else if (d < 0) {
    if (!isnan(s.fallCrit) && -d > s.fallCrit) return Level::CritLow;
    if (!isnan(s.fallWarn) && -d > s.fallWarn) return Level::Low;
  }
  return Level::Ok;
}

int severity(Level l) {
  switch (l) {
    case Level::CritLow:
    case Level::CritHigh: return 2;
    case Level::Low:
    case Level::High: return 1;
    default: return 0;
  }
}

Level worse(Level a, Level b) { return severity(b) > severity(a) ? b : a; }

// Bar scale: from the critical limits (or a quarter range beyond the normal
// range when unset), plus a small margin so limit values stay visible.
struct Scale {
  float lo, hi;
};
Scale barScale(const Slot &s) {
  const float span = s.max - s.min;
  const float lo = isnan(s.critMin) ? s.min - span * 0.25f : s.critMin;
  const float hi = isnan(s.critMax) ? s.max + span * 0.25f : s.critMax;
  const float pad = (hi - lo) * 0.06f;
  return {lo - pad, hi + pad};
}

int barPos(const Scale &sc, float v, int width) {
  float t = (v - sc.lo) / (sc.hi - sc.lo);
  t = t < 0 ? 0 : (t > 1 ? 1 : t);
  return static_cast<int>(t * width);
}

uint32_t levelColor(Level l) {
  switch (l) {
    case Level::Ok: return P->ok;
    case Level::Low:
    case Level::High: return P->warn;
    case Level::CritLow:
    case Level::CritHigh: return P->danger;
    default: return P->faint;
  }
}

// ----------------------------------------------------------- app state -----

struct Card {
  SlotType type = SlotType::Empty;
  lv_obj_t *obj = nullptr, *name = nullptr, *chip = nullptr, *value = nullptr, *unit = nullptr,
           *time = nullptr, *delta = nullptr, *marker = nullptr, *line2 = nullptr;
};

struct App {
  AppConfig cfg;
  uint32_t cfgVersion = 0;
  uint32_t fetchVersion = UINT32_MAX;
  FetchStatus fetch;
  lv_timer_t *timer = nullptr;
  lv_obj_t *greeting = nullptr, *statusDot = nullptr, *statusText = nullptr, *clock = nullptr;
  const char *greetingText = nullptr;
  time_t greetedCycle = -1;
  std::vector<lv_obj_t *> pages;  // only the active one is visible
  std::vector<lv_obj_t *> dots;
  std::vector<Card> cards;  // page * SLOTS_PER_PAGE + slot
  uint32_t page = 0;
  // info page
  lv_obj_t *qr = nullptr, *qrCaption = nullptr;
  String qrUrl;
  std::vector<lv_obj_t *> info;
  // assessment counts from the last header update (used for the advice row)
  int critCount = 0, warnCount = 0, okCount = 0;
  int outdatedCount = -1;  // values too old to assess; cards are refreshed when it changes
} app;

enum InfoRow { INFO_ADVICE, INFO_WIFI, INFO_SIGNAL, INFO_IP, INFO_FETCH, INFO_VALUES, INFO_UPTIME, INFO_MEM, INFO_COUNT };
constexpr const char *INFO_KEYS[INFO_COUNT] = {"Empfehlung", "WLAN", "Signal", "IP-Adresse",
                                               "Letzte Abfrage", "Werte", "Laufzeit", "Freier Speicher"};

const Reading *readingAt(size_t idx) {
  if (app.fetch.configVersion != app.cfgVersion || idx >= app.fetch.readings.size()) return nullptr;
  return &app.fetch.readings[idx];
}

// ---------------------------------------------------------------- paging ----

constexpr int DOT = 8, DOT_ACTIVE = 26;

void animWidth(void *obj, int32_t v) { lv_obj_set_width(static_cast<lv_obj_t *>(obj), v); }

// Only the tiny indicator row is animated: cheap to redraw, so it stays fluid.
void animateDot(lv_obj_t *dot, int32_t from, int32_t to, lv_anim_path_cb_t path, uint32_t ms) {
  lv_anim_t a;
  lv_anim_init(&a);
  lv_anim_set_var(&a, dot);
  lv_anim_set_exec_cb(&a, animWidth);
  lv_anim_set_values(&a, from, to);
  lv_anim_set_duration(&a, ms);
  lv_anim_set_path_cb(&a, path);
  lv_anim_start(&a);
}

void styleDots() {
  for (size_t i = 0; i < app.dots.size(); i++)
    lv_obj_set_style_bg_color(app.dots[i], c(i == app.page ? P->text : P->divider), 0);
}

void showPage(uint32_t page) {
  if (page >= app.pages.size()) page = 0;
  for (size_t i = 0; i < app.pages.size(); i++) {
    if (i == page)
      lv_obj_remove_flag(app.pages[i], LV_OBJ_FLAG_HIDDEN);
    else
      lv_obj_add_flag(app.pages[i], LV_OBJ_FLAG_HIDDEN);
  }
  app.page = page;
  styleDots();
}

void goToPage(int target) {
  const int count = static_cast<int>(app.pages.size());
  lv_obj_t *active = app.dots[app.page];
  if (target < 0 || target >= count) {  // edge: little "boing" on the active dot
    animateDot(active, DOT_ACTIVE + 12, DOT_ACTIVE, lv_anim_path_overshoot, 450);
    return;
  }
  animateDot(active, DOT_ACTIVE, DOT, lv_anim_path_ease_out, 220);
  showPage(target);
  animateDot(app.dots[target], DOT, DOT_ACTIVE, lv_anim_path_overshoot, 420);
}

void onGesture(lv_event_t *) {
  lv_dir_t dir = lv_indev_get_gesture_dir(lv_indev_active());
  if (dir == LV_DIR_LEFT)
    goToPage(static_cast<int>(app.page) + 1);
  else if (dir == LV_DIR_RIGHT)
    goToPage(static_cast<int>(app.page) - 1);
}

// ------------------------------------------------------------- building ----

lv_obj_t *cardBase(lv_obj_t *parent, size_t slot) {
  lv_obj_t *o = plainObj(parent);
  lv_obj_set_pos(o, MARGIN + (slot % 3) * (CARD_W + GAP), 28 + (slot / 3) * (CARD_H + GAP));
  lv_obj_set_size(o, CARD_W, CARD_H);
  lv_obj_set_style_radius(o, 14, 0);
  lv_obj_set_style_bg_color(o, c(P->card), 0);
  lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
  return o;
}

void buildMetricCard(Card &card, const Slot &slot) {
  lv_obj_t *o = card.obj;
  card.name = label(o, F.small, P->muted, slot.name.c_str());
  lv_obj_set_pos(card.name, 16, 14);
  lv_obj_set_width(card.name, CARD_W - 16 - 40);  // leaves room for the status icon
  lv_label_set_long_mode(card.name, LV_LABEL_LONG_MODE_DOTS);

  // Status icon only (built-in font carries the LV_SYMBOL_* glyphs).
  card.chip = label(o, &lv_font_montserrat_16, P->faint, LV_SYMBOL_REFRESH);
  lv_obj_align(card.chip, LV_ALIGN_TOP_RIGHT, -16, 14);

  card.value = label(o, F.value, P->text, "—");
  lv_obj_set_pos(card.value, 14, 34);
  card.unit = label(o, F.text, P->muted, slot.unit.c_str());
  lv_obj_align_to(card.unit, card.value, LV_ALIGN_OUT_RIGHT_BOTTOM, 6, -9);

  lv_obj_t *track = plainObj(o);
  lv_obj_set_pos(track, BAR_X, BAR_Y);
  lv_obj_set_size(track, BAR_W, 6);
  lv_obj_set_style_bg_color(track, c(P->track), 0);
  lv_obj_set_style_bg_opa(track, LV_OPA_COVER, 0);

  const Scale sc = barScale(slot);
  const int x0 = barPos(sc, slot.min, BAR_W), x1 = barPos(sc, slot.max, BAR_W);
  lv_obj_t *range = plainObj(track);  // normal range on the scale
  lv_obj_set_pos(range, x0, 0);
  lv_obj_set_size(range, x1 - x0, 6);
  lv_obj_set_style_bg_color(range, c(P->range), 0);
  lv_obj_set_style_bg_opa(range, LV_OPA_COVER, 0);

  for (float limit : {slot.critMin, slot.critMax}) {  // ticks at the critical limits
    if (isnan(limit)) continue;
    lv_obj_t *tick = plainObj(o);
    lv_obj_set_pos(tick, BAR_X + barPos(sc, limit, BAR_W) - 1, BAR_Y - 3);
    lv_obj_set_size(tick, 2, 12);
    lv_obj_set_style_bg_color(tick, c(P->danger), 0);
    lv_obj_set_style_bg_opa(tick, LV_OPA_COVER, 0);
  }

  card.marker = plainObj(o);
  lv_obj_set_size(card.marker, 4, 16);
  lv_obj_set_style_radius(card.marker, 2, 0);
  lv_obj_set_style_bg_opa(card.marker, LV_OPA_COVER, 0);
  lv_obj_add_flag(card.marker, LV_OBJ_FLAG_HIDDEN);

  card.delta = label(o, F.small, P->faint, "");  // change vs. 24 h ago
  lv_obj_set_pos(card.delta, 16, 114);
  lv_obj_set_width(card.delta, 118);
  lv_label_set_long_mode(card.delta, LV_LABEL_LONG_MODE_DOTS);

  card.time = label(o, F.small, P->faint, "");
  lv_obj_set_width(card.time, 90);
  lv_obj_set_style_text_align(card.time, LV_TEXT_ALIGN_RIGHT, 0);
  lv_label_set_long_mode(card.time, LV_LABEL_LONG_MODE_DOTS);
  lv_obj_align(card.time, LV_ALIGN_TOP_RIGHT, -16, 114);
}

void buildPlaceholderCard(Card &card, const char *title) {
  card.name = label(card.obj, F.small, P->muted, title);
  lv_obj_set_pos(card.name, 16, 14);
  card.value = label(card.obj, F.value, P->text, "—");
  lv_obj_set_pos(card.value, 14, 40);
  card.line2 = label(card.obj, F.small, P->muted, "");
  lv_obj_set_pos(card.line2, 16, 110);
  lv_obj_set_width(card.line2, CARD_W - 32);
  lv_label_set_long_mode(card.line2, LV_LABEL_LONG_MODE_DOTS);
}

lv_obj_t *pageTitle(lv_obj_t *page, const char *text) {
  lv_obj_t *title = label(page, F.small, P->faint, text);
  lv_obj_set_style_text_letter_space(title, 2, 0);
  lv_obj_set_pos(title, MARGIN + 4, 0);
  return title;
}

void buildPage(lv_obj_t *pageObj, size_t p) {
  const Page &page = app.cfg.pages[p];
  pageTitle(pageObj, page.title.c_str());

  for (size_t i = 0; i < page.slots.size() && i < settings::SLOTS_PER_PAGE; i++) {
    const Slot &slot = page.slots[i];
    Card &card = app.cards[p * settings::SLOTS_PER_PAGE + i];
    card.type = slot.type;
    if (slot.type == SlotType::Empty) continue;
    card.obj = cardBase(pageObj, i);
    switch (slot.type) {
      case SlotType::Metric: buildMetricCard(card, slot); break;
      case SlotType::Clock: buildPlaceholderCard(card, "Uhrzeit"); break;
      case SlotType::LastFetch: buildPlaceholderCard(card, "Letzte Abfrage"); break;
      default: break;
    }
  }
}

void buildInfoPage(lv_obj_t *pageObj) {
  pageTitle(pageObj, "System");

  lv_obj_t *box = plainObj(pageObj);  // QR needs a light quiet zone
  lv_obj_set_pos(box, MARGIN, 28);
  lv_obj_set_size(box, 196, 196);
  lv_obj_set_style_radius(box, 14, 0);
  lv_obj_set_style_bg_color(box, c(P->qrLight), 0);
  lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
  app.qr = lv_qrcode_create(box);
  lv_qrcode_set_size(app.qr, 168);
  lv_qrcode_set_dark_color(app.qr, c(P->qrDark));
  lv_qrcode_set_light_color(app.qr, c(P->qrLight));
  lv_obj_center(app.qr);
  app.qrUrl = "";

  lv_obj_t *caption = label(pageObj, F.text, P->text, "Konfiguration");
  lv_obj_set_pos(caption, MARGIN + 2, 236);
  app.qrCaption = label(pageObj, F.small, P->accent, "");
  lv_obj_set_pos(app.qrCaption, MARGIN + 2, 264);

  app.info.assign(INFO_COUNT, nullptr);
  for (int i = 0; i < INFO_COUNT; i++) {
    lv_obj_t *key = label(pageObj, F.small, P->faint, INFO_KEYS[i]);
    lv_obj_set_pos(key, 290, 34 + i * 36);
    app.info[i] = label(pageObj, F.text, P->text, "—");
    lv_obj_set_pos(app.info[i], 440, 30 + i * 36);
    lv_obj_set_width(app.info[i], SCREEN_W - 440 - MARGIN);
    lv_label_set_long_mode(app.info[i], LV_LABEL_LONG_MODE_DOTS);
  }
}

void tick(lv_timer_t *);

void buildApp() {
  app.cfg = settings::config(&app.cfgVersion);
  app.fetchVersion = UINT32_MAX;
  app.outdatedCount = -1;
  app.greetedCycle = -1;  // pick a fresh greeting
  app.cards.assign(app.cfg.pages.size() * settings::SLOTS_PER_PAGE, Card{});
  applyTheme(app.cfg.lightTheme);

  lv_obj_t *scr = newScreen();
  lv_obj_add_event_cb(scr, onGesture, LV_EVENT_GESTURE, nullptr);

  lv_obj_t *title = label(scr, F.title, P->text, "Wassermonitor");
  lv_obj_set_style_text_letter_space(title, 1, 0);
  lv_obj_set_pos(title, 32, 18);

  lv_obj_t *row = plainObj(scr);
  lv_obj_set_pos(row, 34, 64);
  lv_obj_set_size(row, SCREEN_W - 34 - 150, LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(row, 12, 0);
  app.greeting = label(row, F.text, P->muted, "");
  app.statusDot = plainObj(row);  // neutral divider between greeting and status
  lv_obj_set_size(app.statusDot, 6, 6);
  lv_obj_set_style_radius(app.statusDot, 3, 0);
  lv_obj_set_style_bg_opa(app.statusDot, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_color(app.statusDot, c(P->divider), 0);
  app.statusText = label(row, F.text, P->faint, "");
  lv_obj_set_flex_grow(app.statusText, 1);
  lv_label_set_long_mode(app.statusText, LV_LABEL_LONG_MODE_DOTS);

  app.clock = label(scr, F.text, P->muted, "");
  lv_obj_align(app.clock, LV_ALIGN_TOP_RIGHT, -32, 26);

  lv_obj_t *pager = plainObj(scr);
  lv_obj_set_pos(pager, 0, PAGES_Y);
  lv_obj_set_size(pager, SCREEN_W, PAGES_H);

  const size_t count = app.cfg.pages.size() + 1;
  app.pages.clear();
  for (size_t p = 0; p < count; p++) {
    lv_obj_t *pageObj = plainObj(pager);
    lv_obj_set_size(pageObj, SCREEN_W, PAGES_H);
    if (p < app.cfg.pages.size())
      buildPage(pageObj, p);
    else
      buildInfoPage(pageObj);
    app.pages.push_back(pageObj);
  }

  lv_obj_t *dotsRow = plainObj(scr);
  lv_obj_set_size(dotsRow, LV_SIZE_CONTENT, DOT);
  lv_obj_set_flex_flow(dotsRow, LV_FLEX_FLOW_ROW);
  lv_obj_set_style_pad_column(dotsRow, 8, 0);
  app.dots.clear();
  for (size_t i = 0; i < count; i++) {
    lv_obj_t *dot = plainObj(dotsRow);
    lv_obj_set_size(dot, DOT, DOT);
    lv_obj_set_style_radius(dot, DOT / 2, 0);
    lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
    app.dots.push_back(dot);
  }
  lv_obj_align(dotsRow, LV_ALIGN_BOTTOM_MID, 0, -20);

  showPage(app.page);
  lv_obj_set_width(app.dots[app.page], DOT_ACTIVE);

  loadScreen(scr);
  tick(nullptr);
}

// ------------------------------------------------------------- updating ----

void updateMetricCard(Card &card, const Slot &slot, const Reading *r, time_t now) {
  const bool hasValue = r && r->state == Reading::State::Ok;
  const bool current = isCurrent(slot, r, now);
  const Level level = current ? evaluate(slot, *r) : Level::Unknown;

  setText(card.value, hasValue ? formatNumber(r->value, slot.decimals).c_str() : "—");
  setColor(card.value, current ? P->text : P->faint);
  lv_obj_align_to(card.unit, card.value, LV_ALIGN_OUT_RIGHT_BOTTOM, 6, -9);

  const char *chip;
  switch (level) {
    case Level::Ok: chip = LV_SYMBOL_OK; break;
    case Level::Low:
    case Level::CritLow: chip = LV_SYMBOL_DOWN; break;  // critical = same arrow, red
    case Level::High:
    case Level::CritHigh: chip = LV_SYMBOL_UP; break;
    default: chip = (!r || r->state == Reading::State::Pending) ? LV_SYMBOL_REFRESH : LV_SYMBOL_WARNING; break;
  }
  setText(card.chip, chip);
  setColor(card.chip, levelColor(level));
  lv_obj_align(card.chip, LV_ALIGN_TOP_RIGHT, -16, 14);

  // Card frame shows the worse of absolute value and 24 h change.
  const Level deltaLevel = current ? evaluateDelta(slot, *r) : Level::Unknown;
  const Level overall = worse(level, deltaLevel);
  lv_obj_set_style_border_color(card.obj, c(levelColor(overall)), 0);
  lv_obj_set_style_border_width(card.obj, severity(overall) > 0 ? 2 : 0, 0);

  const float d = current ? delta(slot, *r) : NAN;
  if (isnan(d)) {
    setText(card.delta, hasValue ? "24 h: —" : "");
    setColor(card.delta, P->faint);
  } else {
    const int dec = slot.deltaPercent ? (fabsf(d) < 10 ? 1 : 0) : slot.decimals;
    String unit = slot.deltaPercent ? String(" %") : slot.unit == "%" ? String(" Pkt.") : slot.unit.isEmpty() ? String("") : " " + slot.unit;
    String txt = String("24 h: ") + (d > 0 ? "+" : d < 0 ? "−" : "±") + formatNumber(fabsf(d), dec) + unit;
    setText(card.delta, txt.c_str());
    setColor(card.delta, deltaLevel == Level::Ok ? P->muted : levelColor(deltaLevel));
  }

  if (hasValue) {
    lv_obj_set_pos(card.marker, BAR_X + barPos(barScale(slot), r->value, BAR_W - 4), BAR_Y - 5);
    lv_obj_set_style_bg_color(card.marker, c(current ? levelColor(level) : P->faint), 0);
    lv_obj_remove_flag(card.marker, LV_OBJ_FLAG_HIDDEN);

    const bool today = formatTime(r->sampledAt, "%F") == formatTime(time(nullptr), "%F");
    String t2 = formatTime(r->sampledAt, today ? "%H:%M" : "%d.%m. %H:%M");
    if (!current || !r->error.isEmpty()) t2 = String(LV_SYMBOL_WARNING " ") + t2;  // old / fetch failed
    setText(card.time, t2.c_str());
  } else {
    lv_obj_add_flag(card.marker, LV_OBJ_FLAG_HIDDEN);
    setText(card.time, r ? r->error.c_str() : "");
  }
}

void updatePlaceholders(time_t now) {
  int okCount = 0, metricCount = 0;
  for (size_t p = 0; p < app.cfg.pages.size(); p++)
    for (size_t i = 0; i < app.cfg.pages[p].slots.size(); i++) {
      if (app.cfg.pages[p].slots[i].type != SlotType::Metric) continue;
      metricCount++;
      const Reading *r = readingAt(p * settings::SLOTS_PER_PAGE + i);
      if (isCurrent(app.cfg.pages[p].slots[i], r, now) && r->error.isEmpty()) okCount++;
    }

  static const char *WEEKDAYS[] = {"Sonntag", "Montag", "Dienstag", "Mittwoch", "Donnerstag", "Freitag", "Samstag"};
  static const char *MONTHS[] = {"Januar", "Februar", "März", "April", "Mai", "Juni", "Juli",
                                 "August", "September", "Oktober", "November", "Dezember"};
  for (Card &card : app.cards) {
    if (card.type == SlotType::Clock) {
      if (!timeValid()) continue;
      struct tm tm;
      localtime_r(&now, &tm);
      setText(card.value, formatTime(now, "%H:%M").c_str());
      String date = String(WEEKDAYS[tm.tm_wday]) + ", " + tm.tm_mday + ". " + MONTHS[tm.tm_mon];
      setText(card.line2, date.c_str());
    } else if (card.type == SlotType::LastFetch) {
      setText(card.value, app.fetch.lastCycle ? formatTime(app.fetch.lastCycle, "%H:%M").c_str() : "—");
      String line;
      if (app.fetch.running) {
        line = LV_SYMBOL_REFRESH " Abfrage läuft …";
      } else if (app.fetch.nextCycle) {
        long mins = (app.fetch.nextCycle - now + 59) / 60;
        line = String(okCount) + "/" + metricCount + " aktuell · nächste " +
               (mins > 0 ? "in " + String(mins) + " min" : String("gleich"));
      } else {
        line = WiFi.isConnected() ? "warte auf Uhrzeit …" : "warte auf WLAN …";
      }
      setText(card.line2, line.c_str());
    }
  }
}

void updateHeader(time_t now) {
  int crit = 0, warn = 0, ok = 0, missing = 0;
  for (size_t p = 0; p < app.cfg.pages.size(); p++)
    for (size_t i = 0; i < app.cfg.pages[p].slots.size(); i++) {
      const Slot &slot = app.cfg.pages[p].slots[i];
      if (slot.type != SlotType::Metric) continue;
      const Reading *r = readingAt(p * settings::SLOTS_PER_PAGE + i);
      if (!isCurrent(slot, r, now)) {
        if (r && r->state != Reading::State::Pending) missing++;
        continue;
      }
      switch (severity(worse(evaluate(slot, *r), evaluateDelta(slot, *r)))) {
        case 2: crit++; break;
        case 1: warn++; break;
        default: ok++; break;
      }
    }

  app.critCount = crit;
  app.warnCount = warn;
  app.okCount = ok;

  // One critical value (absolute or 24 h change) locks extraction; the lock
  // holds until 48 h after the last critical value (persisted by settings).
  if (crit && timeValid()) settings::noteCritical(now);
  const time_t lockUntil = settings::lockUntil();
  const bool locked = timeValid() && now < lockUntil;

  String status;
  uint32_t color;
  if (crit) {
    status = "Keine Entnahme – " + String(crit) + (crit == 1 ? " Wert kritisch" : " Werte kritisch");
    color = P->danger;
  } else if (locked) {
    status = "Keine Entnahme bis " + formatTime(lockUntil, "%d.%m. %H:%M");
    color = P->danger;
  } else if (!WiFi.isConnected()) {
    status = "Keine WLAN-Verbindung";
    color = P->warn;
  } else if (warn) {
    status = warn == 1 ? String("Ein Wert auffällig") : String(warn) + " Werte auffällig";
    color = P->warn;
  } else if (ok == 0 && missing == 0) {
    status = "Daten werden geladen …";
    color = P->faint;
  } else if (ok == 0) {
    status = "Keine aktuellen Daten";
    color = P->muted;
  } else if (missing) {
    status = "Alles im Bereich · " + String(missing) + " ohne aktuelle Daten";
    color = P->muted;
  } else {
    status = "Alles im grünen Bereich";
    color = P->ok;
  }
  setText(app.statusText, status.c_str());
  setColor(app.statusText, color);

  // New greeting with every completed fetch (and once the clock is known).
  const time_t cycle = timeValid() ? app.fetch.lastCycle : -2;
  if (cycle != app.greetedCycle) {
    app.greetedCycle = cycle;
    app.greetingText = randomGreeting(now, app.greetingText);
    setText(app.greeting, app.greetingText);
  }

  String clock = timeValid() ? formatTime(now, "%H:%M") : String("");
  clock += WiFi.isConnected() ? "   " LV_SYMBOL_WIFI : "   " LV_SYMBOL_WARNING;
  setText(app.clock, clock.c_str());
  lv_obj_align(app.clock, LV_ALIGN_TOP_RIGHT, -32, 26);
}

void updateInfo(time_t now) {
  const bool online = WiFi.isConnected();
  String url = online ? "http://" + WiFi.localIP().toString() + "/" : String("");
  if (url != app.qrUrl) {
    app.qrUrl = url;
    lv_qrcode_update(app.qr, url.c_str(), url.length());
    setText(app.qrCaption, online ? url.c_str() : "offline");
  }
  if (app.page != app.pages.size() - 1) return;  // rest only matters while visible

  char buf[64];
  const time_t lockUntil = settings::lockUntil();
  const bool locked = timeValid() && now < lockUntil;
  // Advice on taking water, derived from the same assessment as the header.
  String advice;
  uint32_t adviceColor;
  if (locked) {
    advice = "Nicht entnehmen bis " + formatTime(lockUntil, "%d.%m. %H:%M");
    adviceColor = P->danger;
  } else if (app.critCount) {
    advice = "Nicht entnehmen";
    adviceColor = P->danger;
  } else if (app.okCount + app.warnCount == 0) {
    advice = "Unklar – keine aktuellen Daten";
    adviceColor = P->muted;
  } else if (app.warnCount) {
    advice = "Möglich, Werte beobachten";
    adviceColor = P->warn;
  } else {
    advice = "Entnahme möglich";
    adviceColor = P->ok;
  }
  setText(app.info[INFO_ADVICE], advice.c_str());
  setColor(app.info[INFO_ADVICE], adviceColor);
  setText(app.info[INFO_WIFI], online ? WiFi.SSID().c_str() : "getrennt");
  snprintf(buf, sizeof buf, "%d dBm", online ? WiFi.RSSI() : 0);
  setText(app.info[INFO_SIGNAL], online ? buf : "—");
  setText(app.info[INFO_IP], online ? WiFi.localIP().toString().c_str() : "—");
  setText(app.info[INFO_FETCH],
          app.fetch.lastCycle ? formatTime(app.fetch.lastCycle, "%d.%m. %H:%M").c_str() : "—");

  int metrics = 0, okCount = 0;
  for (size_t p = 0; p < app.cfg.pages.size(); p++)
    for (size_t i = 0; i < app.cfg.pages[p].slots.size(); i++) {
      const Slot &slot = app.cfg.pages[p].slots[i];
      if (slot.type != SlotType::Metric) continue;
      metrics++;
      if (isCurrent(slot, readingAt(p * settings::SLOTS_PER_PAGE + i), now)) okCount++;
    }
  snprintf(buf, sizeof buf, "%d von %d aktuell · alle %u min", okCount, metrics, app.cfg.fetchMinutes);
  setText(app.info[INFO_VALUES], buf);

  uint32_t up = millis() / 1000;
  snprintf(buf, sizeof buf, "%lu T %02lu:%02lu", (unsigned long)(up / 86400), (unsigned long)(up / 3600 % 24),
           (unsigned long)(up / 60 % 60));
  setText(app.info[INFO_UPTIME], buf);
  snprintf(buf, sizeof buf, "%u KB intern · %u KB PSRAM",
           (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
           (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
  setText(app.info[INFO_MEM], buf);
}

int countOutdated(time_t now) {
  int n = 0;
  for (size_t p = 0; p < app.cfg.pages.size(); p++)
    for (size_t i = 0; i < app.cfg.pages[p].slots.size(); i++) {
      const Slot &slot = app.cfg.pages[p].slots[i];
      const Reading *r = readingAt(p * settings::SLOTS_PER_PAGE + i);
      if (slot.type == SlotType::Metric && r && r->state == Reading::State::Ok && !isCurrent(slot, r, now)) n++;
    }
  return n;
}

void tick(lv_timer_t *) {
  if (settings::version() != app.cfgVersion) {
    buildApp();  // calls tick() again
    return;
  }
  const time_t now = time(nullptr);
  const uint32_t fv = fetcher::version();
  bool refresh = false;
  if (fv != app.fetchVersion) {
    app.fetchVersion = fv;
    app.fetch = fetcher::status();
    refresh = true;
  }
  // Values also age without a new fetch (e.g. long interval).
  const int outdated = countOutdated(now);
  if (outdated != app.outdatedCount) {
    app.outdatedCount = outdated;
    refresh = true;
  }
  if (refresh) {
    for (size_t p = 0; p < app.cfg.pages.size(); p++)
      for (size_t i = 0; i < app.cfg.pages[p].slots.size(); i++) {
        Card &card = app.cards[p * settings::SLOTS_PER_PAGE + i];
        if (card.type == SlotType::Metric)
          updateMetricCard(card, app.cfg.pages[p].slots[i], readingAt(p * settings::SLOTS_PER_PAGE + i), now);
      }
  }
  updateHeader(now);
  updatePlaceholders(now);
  updateInfo(now);
}

// The monitor screen is deleted when another screen is loaded; its timer must
// not touch the freed objects afterwards.
void stopApp() {
  if (!app.timer) return;
  lv_timer_delete(app.timer);
  app.timer = nullptr;
}

}  // namespace

void showMessage(const String &title, const String &text) {
  display::lock();
  stopApp();
  ensureFonts();
  applyTheme(settings::config().lightTheme);
  lv_obj_t *scr = newScreen();
  lv_obj_t *t = label(scr, F.title, P->text, title.c_str());
  lv_obj_align(t, LV_ALIGN_CENTER, 0, -22);
  lv_obj_t *s = label(scr, F.text, P->muted, text.c_str());
  lv_obj_align(s, LV_ALIGN_CENTER, 0, 26);
  loadScreen(scr);
  display::unlock();
}

void showSetup(const String &apSsid, const String &apPass, const String &note) {
  display::lock();
  stopApp();
  ensureFonts();
  applyTheme(settings::config().lightTheme);
  lv_obj_t *scr = newScreen();

  lv_obj_t *title = label(scr, F.title, P->text, "Wassermonitor");
  lv_obj_set_style_text_letter_space(title, 1, 0);
  lv_obj_set_pos(title, 48, 40);
  lv_obj_t *sub = label(scr, F.text, P->accent, "Einrichtung");
  lv_obj_set_pos(sub, 50, 86);

  struct Step {
    const char *head;
    String detail;
  };
  const Step steps[] = {
      {"1   Mit dem Setup-WLAN verbinden", "Netzwerk  " + apSsid + "\nPasswort   " + apPass},
      {"2   Seite öffnen", "öffnet sich meist von selbst, sonst http://192.168.4.1"},
      {"3   Heim-WLAN wählen und speichern", "danach startet der Monitor neu"},
  };
  int y = 140;
  for (const Step &s : steps) {
    lv_obj_t *h = label(scr, F.text, P->text, s.head);
    lv_obj_set_pos(h, 50, y);
    lv_obj_t *d = label(scr, F.small, P->muted, s.detail.c_str());
    lv_obj_set_pos(d, 82, y + 30);
    y += s.detail.indexOf('\n') >= 0 ? 104 : 80;
  }

  lv_obj_t *box = plainObj(scr);
  lv_obj_set_size(box, 236, 236);
  lv_obj_set_pos(box, 516, 110);
  lv_obj_set_style_radius(box, 18, 0);
  lv_obj_set_style_bg_color(box, c(P->qrLight), 0);
  lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
  lv_obj_t *qr = lv_qrcode_create(box);
  lv_qrcode_set_size(qr, 200);
  lv_qrcode_set_dark_color(qr, c(P->qrDark));
  lv_qrcode_set_light_color(qr, c(P->qrLight));
  String wifiQr = "WIFI:T:WPA;S:" + apSsid + ";P:" + apPass + ";;";
  lv_qrcode_update(qr, wifiQr.c_str(), wifiQr.length());
  lv_obj_center(qr);
  lv_obj_t *cap = label(scr, F.small, P->muted, "QR-Code scannen zum Verbinden");
  lv_obj_align_to(cap, box, LV_ALIGN_OUT_BOTTOM_MID, 0, 14);

  if (!note.isEmpty()) {
    lv_obj_t *n = label(scr, F.small, P->warn, (LV_SYMBOL_WARNING "  " + note).c_str());
    lv_obj_set_pos(n, 50, 430);
  }
  loadScreen(scr);
  display::unlock();
}

void showApp() {
  display::lock();
  ensureFonts();
  buildApp();
  if (!app.timer) app.timer = lv_timer_create(tick, 1000, nullptr);
  display::unlock();
}

}  // namespace ui
