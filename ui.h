// Screens. All functions are safe to call from any task (they take the
// display lock); the monitor screen then updates itself from an LVGL timer.
#pragma once

#include <Arduino.h>

namespace ui {

void showMessage(const String &title, const String &text);
void showSetup(const String &apSsid, const String &apPass, const String &note);
void showApp();

}  // namespace ui
