// Display + touch + LVGL runtime.
//
// Tear-free rendering: the RGB panel gets two PSRAM framebuffers, LVGL renders
// directly into the back buffer (DIRECT mode) and the buffers are swapped only
// after the panel finished scanning out a frame. The RGB bounce buffers (SRAM)
// keep scan-out stable while WiFi/TLS compete for PSRAM bandwidth.
//
// LVGL runs in its own task on core 1. Only that task touches LVGL, except
// code wrapped in lock()/unlock().
#pragma once

namespace display {

bool begin();
void lock();
void unlock();

}  // namespace display
