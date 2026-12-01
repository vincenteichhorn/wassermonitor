#include "display.h"

#include <Arduino.h>
#include <esp_display_panel.hpp>
#include <lvgl.h>

using namespace esp_panel::board;
using namespace esp_panel::drivers;

namespace display {
namespace {

Board *board = nullptr;
SemaphoreHandle_t lvglMutex;
DRAM_ATTR SemaphoreHandle_t frameDone;

// ISR: a framebuffer has been completely sent to the panel.
IRAM_ATTR bool onFrameDone(void *) {
  BaseType_t woken = pdFALSE;
  xSemaphoreGiveFromISR(frameDone, &woken);
  return woken == pdTRUE;
}

// DIRECT mode: px_map is one of the two panel framebuffers and LVGL has
// finished all areas of this frame in it. Show it, then wait until the panel
// stopped reading the other buffer before LVGL may draw into that one.
void flushCb(lv_display_t *disp, const lv_area_t *, uint8_t *px_map) {
  if (lv_display_flush_is_last(disp)) {
    board->getLCD()->switchFrameBufferTo(px_map);
    // Clear a completion that belongs to the previous frame. If the swap's
    // own completion got cleared too, the next one follows ~30 ms later.
    xSemaphoreTake(frameDone, 0);
    xSemaphoreTake(frameDone, pdMS_TO_TICKS(100));
  }
  lv_display_flush_ready(disp);
}

void touchCb(lv_indev_t *, lv_indev_data_t *data) {
  TouchPoint p;
  if (board->getTouch()->readPoints(&p, 1, 0) > 0) {
    data->point.x = p.x;
    data->point.y = p.y;
    data->state = LV_INDEV_STATE_PRESSED;
  } else {
    data->state = LV_INDEV_STATE_RELEASED;
  }
}

void lvglTask(void *) {
  for (;;) {
    lock();
    uint32_t next = lv_timer_handler();
    unlock();
    if (next < 2) next = 2;
    if (next > 10) next = 10;  // keep touch polling responsive
    vTaskDelay(pdMS_TO_TICKS(next));
  }
}

}  // namespace

bool begin() {
  board = new Board();
  if (!board->init()) return false;
  LCD *lcd = board->getLCD();
  lcd->configFrameBufferNumber(2);
  // The arduino-esp32 build puts WiFi/lwIP buffers in PSRAM, so network
  // traffic competes with scan-out for PSRAM bandwidth. More bounce-buffer
  // slack (20 lines ≈ 1.2 ms) and a slightly lower pixel clock prevent the
  // underruns that showed up as glitches while APIs were being fetched.
  auto *bus = static_cast<BusRGB *>(lcd->getBus());
  bus->configRGB_BounceBufferSize(lcd->getFrameWidth() * 20);
  bus->configRGB_FreqHz(14 * 1000 * 1000);
  if (!board->begin()) return false;

  frameDone = xSemaphoreCreateBinary();
  lvglMutex = xSemaphoreCreateRecursiveMutex();
  static DRAM_ATTR int cbUserData;
  lcd->attachRefreshFinishCallback(onFrameDone, &cbUserData);

  lv_init();
  lv_tick_set_cb([]() -> uint32_t { return millis(); });

  const int w = lcd->getFrameWidth();
  const int h = lcd->getFrameHeight();
  void *fb0 = lcd->getFrameBufferByIndex(0);
  void *fb1 = lcd->getFrameBufferByIndex(1);
  if (!fb0 || !fb1) return false;

  lv_display_t *disp = lv_display_create(w, h);
  lv_display_set_color_format(disp, LV_COLOR_FORMAT_RGB565);
  lv_display_set_buffers(disp, fb0, fb1, w * h * sizeof(uint16_t), LV_DISPLAY_RENDER_MODE_DIRECT);
  lv_display_set_flush_cb(disp, flushCb);

  lv_indev_t *indev = lv_indev_create();
  lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
  lv_indev_set_read_cb(indev, touchCb);

  // Same core as the RGB bounce-buffer interrupt (registered by board->begin()
  // on this core): the interrupt then preempts LVGL's PSRAM accesses instead
  // of competing with them from the other core, which caused glitches.
  xTaskCreatePinnedToCore(lvglTask, "lvgl", 10 * 1024, nullptr, 2, nullptr, 1);
  return true;
}

void lock() { xSemaphoreTakeRecursive(lvglMutex, portMAX_DELAY); }
void unlock() { xSemaphoreGiveRecursive(lvglMutex); }

}  // namespace display
