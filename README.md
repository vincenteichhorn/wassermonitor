# Wassermonitor

Water-quality monitor on a **Waveshare ESP32-S3-Touch-LCD-4.3** (800×480 RGB LCD,
GT911 touch). It fetches measurements from HTTP(S) endpoints (by default the
Berlin [Wasserportal](https://wasserportal.berlin.de)) and shows them as cards on
swipeable pages. Configuration happens in a web app hosted by the device.

User guide (German): [ANLEITUNG.md](ANLEITUNG.md). This README covers the technical side.

## Behaviour

- **Setup mode:** used when no WiFi is stored or the stored WiFi can't be
  reached within 20 s. The device opens the WPA2 hotspot `Wassermonitor-Setup`;
  its password is generated at every boot and shown on the display together
  with a join QR code. A captive portal asks for the home SSID and password,
  stores them in NVS and restarts. If WiFi is already stored and nobody joins
  the hotspot, the device restarts after 5 min to retry (for example after a
  router outage).
- **Normal mode:**
  - **Display:** header "Wassermonitor", a short, casual time-of-day greeting (a new
    one after every fetch) and an overall status (all fine / n values out of
    range / danger), pages with up to 6 tiles each, a dot indicator, and a
    final system page with a QR code to the config app plus WiFi, IP, fetch
    and memory status. Swipe left/right to switch pages: the page switches in
    one frame and the indicator dot bounces. Dark or light theme.
  - **Web app:** `http://<ip>/` or `http://wassermonitor.local/`. Edit pages,
    tiles, endpoint URLs, ranges, the fetch interval and the theme; test a URL
    directly from the device; trigger a fetch; see the fetch log; reset the
    configuration to the defaults (theme, WiFi and extraction lock are kept);
    forget the WiFi.

### Tiles

| Type             | Shows                                                                                          |
|------------------|------------------------------------------------------------------------------------------------|
| Metric           | name, status icon (✓ / ⌄ / ⌃), value + unit, range bar with marker and critical ticks, change vs. 24 h ago, measurement time |
| Last fetch       | time of the last fetch cycle, how many values are current, time until the next one             |
| Clock            | current time and date                                                                          |
| Empty            | nothing                                                                                        |

Every metric is assessed twice, and the card frame shows the worse result:

- **Absolute value:** inside the normal range [min, max] = fine, outside =
  warning (yellow), beyond the optional critical limits = critical (red).
- **Change vs. 24 h ago:** compared with the value at the *same time of day*
  yesterday (±2 h), not with the 24 h min/max, because O₂, pH and temperature
  follow a daily cycle. Per metric the change is in % of the old value or
  absolute (unit or %-points), with separate yellow/red thresholds for rise
  and fall (empty = not checked).

Only current values are assessed: a value older than the metric's *max. age*
(default 6 h, oxygen saturation 36 h because the Wasserportal publishes it
only once a day, 24 h for other sources) is shown grey with ⚠ and counts as
"no current data". So an outdated value never yields *Entnahme möglich*.

**Extraction lock:** a single red value (absolute or change) shows *Keine
Entnahme* and locks extraction until 48 h after the last red value. The lock
is persisted in NVS (survives reboots; with 1 h headroom, so after a reboot it
lasts at most 1 h longer, never shorter). The system page phrases this as
advice: *Nicht entnehmen bis …* (red/locked), *Möglich, Werte beobachten*
(yellow values), *Entnahme möglich* (all normal) or *Unklar – keine aktuellen
Daten*. The sensors show when *not* to take water; whether filtered water is
drinkable needs a lab test for germs.

Defaults for the Berlin Spree/Dahme:

| Parameter           | Normal       | Critical      | 24 h change (yellow / red)                    |
|---------------------|--------------|---------------|-----------------------------------------------|
| Temperatur          | 0–22 °C      | > 25 °C       | ±2 / ±4 °C (absolute)                         |
| Leitfähigkeit       | 600–1000 µS/cm | > 1200      | rise 10 / 20 %, fall 10 / 15 %                |
| pH-Wert             | 7,0–8,5      | < 6,5 / > 8,8 | ±0,5 / ±1,0 (absolute, pH is logarithmic)     |
| Sauerstoff gelöst   | 6–16 mg/L    | < 4 mg/L      | fall only: 30 / 50 %                          |
| Sauerstoffsättigung | 70–110 %     | < 60 / > 130 %| fall only: 20 / 40 %-points                   |

Configs saved before these limits existed (or before the move from NVS to
LittleFS) are migrated on boot: ranges still
at the old defaults get the new ones, edited ranges are kept.

If a fetch fails, the last good value is kept and marked with ⚠.

### Endpoint URLs and placeholders

| Placeholder             | Example result      |
|-------------------------|---------------------|
| `{date}`                | `24.11.2026`        |
| `{date-2}`, `{date+1}`  | ± days              |
| `{date-6h}`, `{date-30m}` | ± hours / minutes |
| `{date-1:%Y-%m-%d}`     | any strftime format |

Substituted values are URL-encoded. The web app shows the resolved URL under
each field, and **Testen** fetches it from the device. The expected response
is a `;`-separated CSV `timestamp;value`. The last valid row is used; rows
equal to the header's `Fehlwerte: X` are skipped. Decimal commas are fine.

The defaults use `sdatum={date-2}`: oxygen saturation (`oos`) is reported
sparsely and often only as `-777`, so a short window may contain no valid value.

## Architecture

| File                               | Responsibility                                                                    |
|------------------------------------|-----------------------------------------------------------------------------------|
| `wassermonitor.ino`                | boot flow: WiFi → setup mode or normal mode                                       |
| `display.*`                        | panel, touch, LVGL task, tear-free double buffering                               |
| `ui.*`                             | all screens (setup, message, monitor); reads settings/fetcher snapshots from an LVGL timer |
| `fetcher.*`                        | background fetch task, URL placeholders, streaming CSV parser                     |
| `settings.*`                       | config model, validation, defaults; config file on LittleFS (`ffat` partition), WiFi + lock in NVS |
| `webapp.*`, `webapp_html.h`        | configuration HTTP API and single-page app                                        |
| `provisioning.*`                   | setup hotspot, captive portal                                                     |
| `font_montserrat.c`                | Montserrat TTF rendered at runtime by LVGL TinyTTF (umlauts, °, µ)                |

**Avoiding graphic artefacts and memory contention:**

- LVGL is only touched under the display lock (screen changes from the boot /
  web code, everything else in the LVGL task). Other tasks publish data under
  their own mutex with a version counter, and a 1 s LVGL timer pulls snapshots.
- The LVGL task runs on core 1, the same core as the RGB bounce-buffer
  interrupt, so the interrupt preempts LVGL's PSRAM traffic instead of
  competing with it from the other core. Running LVGL on core 0 caused
  visible glitches.
- A full redraw takes ~100–130 ms (measured: flash, PSRAM and the display
  scan-out share one memory bus; text dominates). Neither SRAM strip rendering
  nor pre-rendered page images got below ~60 ms. So pages switch instantly
  instead of scrolling, and only small elements (the indicator dots) are
  animated.
- Two framebuffers in PSRAM, LVGL DIRECT mode. The buffers swap only after
  the panel has finished scanning out a frame, so there is no tearing.
- RGB bounce buffers in internal SRAM (20 lines) and a 14 MHz pixel clock
  keep the scan-out stable while WiFi/TLS compete for PSRAM bandwidth (this
  core build allocates WiFi buffers in PSRAM).
- LVGL's heap is a 2 MB pool in PSRAM, so internal RAM stays free for WiFi
  and TLS handshakes.
- HTTP/1.0 requests: chunked responses would make HTTPClient busy-poll and
  trip the task watchdog.
- HTTP(S) requests are serialised (one TLS session at a time) and responses
  are parsed as a stream, line by line (256-byte buffer, 512 KB cap).
- Labels are only re-set when their text changes, so nothing is redrawn
  needlessly.
- Flash writes stall the RGB interrupt (the core is built without
  `CONFIG_LCD_RGB_ISR_IRAM_SAFE`), so they only happen when settings are
  saved. `WiFi.persistent(false)` prevents writes on every connect. LittleFS
  is mounted before the display starts, because the first mount formats it.
- The config (up to ~35 KB) is a file on LittleFS, not an NVS blob: the 20 KB
  NVS partition cannot hold a full 8-page config. It is written to a temp file
  and renamed, so a power cut never leaves a partial config.

## Software stack

| Component                                              | Version | Note                                                                       |
|--------------------------------------------------------|---------|----------------------------------------------------------------------------|
| `esp32:esp32` core                                     | 3.3.13  | **Must stay on 3.x**: ESP32_Display_Panel 1.0.4 does not compile on core 4.0 |
| ESP32_Display_Panel (+ ESP32_IO_Expander, esp-lib-utils) | 1.0.4   | Waveshare 4.3 board preset                                                 |
| lvgl                                                   | 9.3.0   | UI, TinyTTF, QR code                                                       |
| ArduinoJson                                            | 7.4.3   | config + API                                                               |

## Setup (once per machine)

```sh
arduino-cli config add board_manager.additional_urls https://espressif.github.io/arduino-esp32/package_esp32_index.json
arduino-cli core update-index
arduino-cli core install esp32:esp32@3.3.13
arduino-cli lib install ESP32_Display_Panel@1.0.4 lvgl@9.3.0 ArduinoJson@7.4.3

ln -s "$PWD/config/esp_panel_board_supported_conf.h" ~/Arduino/libraries/
ln -s "$PWD/config/lv_conf.h" ~/Arduino/libraries/
```

Both libraries read their config only from `~/Arduino/libraries/`; the real
files live in `config/`. After changing them, rebuild with
`arduino-cli compile --clean .`.

## Build & upload

```sh
arduino-cli compile --upload .
arduino-cli monitor -c baudrate=115200
```

FQBN (in `sketch.yaml`): `esp32:esp32:esp32s3:FlashSize=16M,PSRAM=opi,PartitionScheme=app3M_fat9M_16MB`

## Known limitations

- The web app has no login: anyone on the local network can change the
  configuration or reset the WiFi.
- CSV timestamps are interpreted as MEZ (UTC+1) all year, which is what the
  Wasserportal uses (verified at the 2026 clock changes); they are shown in local
  time with summer time. Other APIs with local or UTC timestamps would be off.
- Only CSV responses are parsed so far.

## License

MIT, see [LICENSE](LICENSE). The embedded Montserrat font (`font_montserrat.c`)
is licensed under the SIL Open Font License 1.1, see
[LICENSE-Montserrat-OFL.txt](LICENSE-Montserrat-OFL.txt).
