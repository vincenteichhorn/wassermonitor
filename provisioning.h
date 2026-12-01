// WiFi setup mode: WPA2 hotspot + captive portal where the user enters the
// home WiFi credentials. Saving stores them in NVS and restarts the device.
#pragma once

#include <Arduino.h>

namespace provisioning {

void begin(const String &reason);  // reason shown on screen, may be empty
void loop();

}  // namespace provisioning
