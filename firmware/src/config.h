// SPDX-License-Identifier: GPL-3.0-or-later
// Compile-time settings, identical for every device of a board type.
// Per-device values (WiFi, server, id, token) are NOT stored here. They live in the
// flash (NVS) and are set over the serial console, see settings.cpp.
#pragma once

#ifndef FW_VERSION
#define FW_VERSION "0.5.1"
#endif

// Timing
#define WIFI_TIMEOUT_MS 15000
#define HTTP_TIMEOUT_MS 15000
#define RETRY_SLEEP_SECONDS 900       // sleep time after an error (WiFi/server problem)
#define MIN_SLEEP_SECONDS 120         // protects the battery if the server sends 0
#define MAX_SLEEP_SECONDS 604800      // 7 days
#define SERIAL_SETUP_WINDOW_MS 10000  // console window after power-on (not after timer wake-ups)
#define SERIAL_LINE_MAX 1500          // longest console line (the CA certificate is about 550 characters)
#define SETUP_AP_TIMEOUT_MS 600000    // the setup access point stops after 10 minutes
#define SETUP_AP_FAIL_TIMEOUT_MS 900000  // after repeated failures the access point stays 15 minutes

// Onboarding (see provisioning.py on the server)
#define CHECKIN_FAILS_BEFORE_AP 6     // failed wake-ups in a row before the setup WLAN opens
#define ENROLL_POLL_MS 5000           // ask the server for the confirmation this often
#define ENROLL_POLL_TOTAL_MS 600000   // give up polling after 10 minutes
#define ENROLL_RETRY_SLEEP_SECONDS 900  // sleep this long when nobody confirms

// Setup button: the BOOT button of the board, three short presses after power-on.
#define SETUP_BUTTON_GPIO 0
#define SETUP_BUTTON_WINDOW_MS 3000
#define SETUP_BUTTON_PRESSES 3

// Write the SSID, password and state on the panel while the setup WLAN is open.
// A full refresh takes about 20 seconds. Set to 0 for flashing many boards without a panel.
#ifndef SETUP_SCREEN
#define SETUP_SCREEN 1
#endif

// ---------------------------------------------------------------------------
// Safety (updates and hangs)
// ---------------------------------------------------------------------------
#define WATCHDOG_SECONDS 180   // restart the device if the firmware hangs for this long
#define OTA_STALL_MS 15000     // abort a firmware download if no data arrives for this long
#define OTA_MAX_FAILS 3        // give up on a firmware version after this many failed installs
#define OTA_MAX_CRASHES 2      // crashes of a freshly installed firmware before going back

// ---------------------------------------------------------------------------
// Display
// ---------------------------------------------------------------------------
// GxEPD2 driver class of the panel. Default: 7.5" black/white/red, 800x480 (GDEW075Z08,
// Waveshare 7.5inch e-Paper (B) V2). Other 800x480 tri-color panels, e.g. GDEY075Z08, use
// GxEPD2_750c_GDEY075Z08. See the GxEPD2 README for the matching class.
#define EPD_DRIVER GxEPD2_750c_Z08
#define EPD_WIDTH 800
#define EPD_HEIGHT 480
// Both board types drive the same 7.5" tri-color panel (GDEW075Z08, 24-pin).

// The server sends two bit planes (black, then red), 1 bit per pixel, 1 = ink.
// GxEPD2 expects 0 = ink, so the planes are inverted when drawing. If black and white
// (or red and white) look swapped in the 'test' pattern, set this to 0.
#define EPD_INVERT 1

#define IMAGE_PLANE_BYTES ((EPD_WIDTH / 8) * EPD_HEIGHT)  // 48000
#define IMAGE_SIZE_BYTES (2 * IMAGE_PLANE_BYTES)          // 96000

// ---------------------------------------------------------------------------
// Board specific pins
// ---------------------------------------------------------------------------
#if defined(BOARD_WAVESHARE_ESP32)
// Waveshare e-Paper ESP32 driver board
#define BOARD_NAME "waveshare_esp32"  // selects the firmware file <board>_<version>.bin
#define PIN_EPD_SCK 13
#define PIN_EPD_MISO 12
#define PIN_EPD_MOSI 14
#define PIN_EPD_CS 15
#define PIN_EPD_DC 27
#define PIN_EPD_RST 26
#define PIN_EPD_BUSY 25
#define PIN_EPD_PWR -1    // panel supply is always on
#define PIN_BATT_ADC -1   // no battery measurement
#define PIN_BATT_ADC_EN -1
#elif defined(BOARD_XIAO_EE05)
// Seeed XIAO ePaper Display Board EE05 (XIAO ESP32-S3 Plus, 24-pin FPC connector).
// Display pins from the EE05 schematic (V1.0). GPIO43/44 are UART0; the console runs
// over USB, so the display can use them.
#define BOARD_NAME "xiao_ee05"
#define PIN_EPD_SCK 7
#define PIN_EPD_MISO -1   // the panel does not send data
#define PIN_EPD_MOSI 9
#define PIN_EPD_CS 44
#define PIN_EPD_DC 10
#define PIN_EPD_RST 38
#define PIN_EPD_BUSY 4
#define PIN_EPD_PWR 43    // load switch for the panel: HIGH = on
// Battery: BAT+ over a 2:1 divider to A0 (GPIO1). GPIO39 switches the divider on only
// while measuring, so that it uses no current during deep sleep.
#define PIN_BATT_ADC 1
#define PIN_BATT_ADC_EN 39
#define BATT_DIVIDER 2.0f  // (R top + R bottom) / R bottom of the divider
#define BATT_SCALE 1.0f    // correct here if the value differs from a multimeter
#else
#error "No board selected. Use one of the environments in platformio.ini."
#endif