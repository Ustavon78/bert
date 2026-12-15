// SPDX-License-Identifier: GPL-3.0-or-later
// Bert display firmware.
//
// Flow after every wake-up:
//   WiFi (slot 1, then slot 2) -> CA (if missing: download and check the fingerprint from the label)
//   -> not confirmed yet? enroll with the code from the label and poll until an admin confirms
//   -> POST /api/checkin -> (update: install and restart)
//                        -> (image: GET /api/image, draw, remember hash) -> deep sleep
//
// Setup: no settings -> the setup WLAN opens by itself. Three short presses on BOOT open it at any
// time. After CHECKIN_FAILS_BEFORE_AP failed wake-ups it opens as well, so nothing stays locked out.

#include <Arduino.h>
#include <WiFi.h>
#include <esp_sleep.h>

#include "api.h"
#include "battery.h"
#include "config.h"
#include "display.h"
#include "enroll.h"
#include "net.h"
#include "ota.h"
#include "settings.h"
#include "setup_ap.h"

static void wifiOff() {
  WiFi.disconnect(true);
  WiFi.mode(WIFI_OFF);
}

[[noreturn]] static void sleepFor(uint32_t seconds) {
  seconds = constrain(seconds, (uint32_t)MIN_SLEEP_SECONDS, (uint32_t)MAX_SLEEP_SECONDS);
  Serial.printf("Sleeping for %u s\n", (unsigned)seconds);
  Serial.flush();
  wifiOff();
  esp_sleep_enable_timer_wakeup((uint64_t)seconds * 1000000ULL);
  esp_deep_sleep_start();
  while (true) {}  // never reached
}

// One wake-up that did not work. After several in a row the setup WLAN opens, so that a wrong
// WLAN, a new router or a wrong server address never locks the display out.
[[noreturn]] static void failAndSleep(uint32_t seconds) {
  int fails = loadFailCount() + 1;
  Serial.printf("Failure %d of %d\n", fails, CHECKIN_FAILS_BEFORE_AP);
  if (fails >= CHECKIN_FAILS_BEFORE_AP) {
    saveFailCount(0);
    Serial.println(F("Too many failures: opening the setup WLAN"));
    runSetupAp(false);
  } else {
    saveFailCount(fails);
  }
  sleepFor(seconds);
}

static bool connectWifi(const String &ssid, const String &pass) {
  if (!ssid.length()) return false;
  Serial.printf("Connecting to '%s'\n", ssid.c_str());
  WiFi.mode(WIFI_STA);
  WiFi.begin(ssid.c_str(), pass.c_str());
  unsigned long start = millis();
  while (WiFi.status() != WL_CONNECTED) {
    if (millis() - start > WIFI_TIMEOUT_MS) return false;
    delay(100);
  }
  Serial.printf("WiFi connected, RSSI %d dBm\n", WiFi.RSSI());
  return true;
}

// Slot 1 first, then the backup slot. An empty second slot is skipped.
static bool connectAnyWifi(const Settings &s) {
  if (connectWifi(s.ssid, s.pass)) return true;
  Serial.println(F("First WLAN failed"));
  WiFi.disconnect(true, true);
  if (!s.ssid2.length()) return false;
  return connectWifi(s.ssid2, s.pass2);
}

// Ask the server for the confirmation and wait for the admin. Never returns without "active".
static void waitForConfirmation(Settings &s) {
  Serial.println(F("Waiting for the confirmation in the admin page"));

  // A code from a label (new device or a new label) always goes to the server first.
  if (s.enrollcode.length() || !s.id.length() || !s.token.length()) {
    EnrollResult result = enrollDevice(s);
    if (result == EnrollResult::WrongCode) {
      Serial.println(F("The code from the label is unknown or already used"));
      if (s.id.length() && s.token.length() && enrollmentState(s) == "active") {
        // The device still has its old identity (an old label was scanned again): keep it.
        Serial.println(F("The old identity is still active, keeping it"));
        clearEnrollCode();
        saveEnrollmentState("active");
        s.enrollcode = "";
        s.state = "active";
        return;
      }
      displayMessage(F("Bert einrichten"), F("Code ungültig"), F("BOOT dreimal: neu einrichten"));
      runSetupAp(true);  // let the user scan a new label
      sleepFor(ENROLL_RETRY_SLEEP_SECONDS);
    }
    if (result != EnrollResult::Ok) failAndSleep(ENROLL_RETRY_SLEEP_SECONDS);
  }

  displayMessage(F("Bert einrichten"), s.id.length() ? String("Gerät " + s.id) : String("Neues Gerät"),
                 F("Wartet auf Freigabe"));
  watchdogFeed();

  unsigned long start = millis();
  while (millis() - start < ENROLL_POLL_TOTAL_MS) {
    watchdogFeed();  // waiting for an admin can take several minutes
    String state = enrollmentState(s);
    if (state == "active") {
      saveEnrollmentState("active");
      s.state = "active";
      Serial.println(F("Confirmed by the admin"));
      return;
    }
    if (state == "invalid") {
      // The server does not know this id (any more), for example the device was deleted.
      Serial.println(F("The server does not know this device: forgetting id and token"));
      clearEnrollment();
      s.id = "";
      s.token = "";
      s.state = "";
      s.enrollcode = "";
      displayMessage(F("Bert einrichten"), F("Gerät unbekannt"), F("BOOT dreimal: neu einrichten"));
      runSetupAp(false);
      sleepFor(ENROLL_RETRY_SLEEP_SECONDS);
    }
    delay(ENROLL_POLL_MS);
  }
  Serial.println(F("Nobody confirmed the device yet"));
  sleepFor(ENROLL_RETRY_SLEEP_SECONDS);
}

// Download the pending image and draw it.
static void updateImage(const Settings &settings, uint8_t *imageBuffer) {
  if (!imageBuffer) {
    Serial.println(F("Not enough memory for the image"));
    return;
  }
  String receivedHash;
  if (!downloadImage(settings, imageBuffer, IMAGE_SIZE_BYTES, receivedHash)) {
    Serial.println(F("Image download failed, will retry at next wake-up"));
    return;
  }
  wifiOff();  // the radio is not needed while the panel refreshes
  Serial.println(F("Drawing (takes about 20 seconds)..."));
  displayShow(imageBuffer, imageBuffer + IMAGE_PLANE_BYTES);
  // Store the hash from the download header, not from the check-in answer: the server
  // may have rendered a newer image in between. Only after the panel is done.
  saveHash(receivedHash);
  Serial.printf("Hash stored: %s\n", receivedHash.c_str());
}

void setup() {
  Serial.setRxBufferSize(2048);  // the console receives long lines (the CA certificate)
  Serial.begin(115200);
  delay(300);
  Serial.printf("\nBert firmware %s (%s)\n", FW_VERSION, BOARD_NAME);
  int battery = batteryMillivolts();
  if (battery > 0) Serial.printf("Battery %d mV\n", battery);

  // Must come first: goes back to the previous firmware if a fresh update keeps crashing.
  otaBootCheck();
  clockInit();  // TLS needs a plausible date, see net.cpp
#ifdef OTA_TEST_CRASH
  Serial.println(F("TEST BUILD: crashing on purpose"));
  delay(200);
  abort();
#endif

  Settings settings;
  loadSettings(settings);

  // The console and the BOOT button work only after power-on/reset, not after a timer wake-up.
  bool coldStart = esp_sleep_get_wakeup_cause() == ESP_SLEEP_WAKEUP_UNDEFINED;
  bool buttonSetup = coldStart && setupButtonPressed();
  if (coldStart) {
    runSerialSetup(false);  // a short window, incomplete devices no longer wait here
    loadSettings(settings);
  }

  if (!isConfigured(settings) || buttonSetup) {
    Serial.println(isConfigured(settings) ? F("Setup WLAN requested by the button")
                                         : F("No settings yet, opening the setup WLAN"));
    runSetupAp(!isConfigured(settings));
    // The access point ended without saving.
    displayMessage(F("Bert einrichten"), F("Einrichtung offen"),
                   F("BOOT dreimal kurz drücken"), F("oder am Server 'setup-wlan'"));
    sleepFor(ENROLL_RETRY_SLEEP_SECONDS);
  }

  watchdogStart();  // from here on a hanging firmware restarts itself

  // Reserve the image buffer before WiFi starts, while the heap is not fragmented yet.
  uint8_t *imageBuffer = displayAllocBuffer();

  if (!connectAnyWifi(settings)) {
    Serial.println(F("WiFi connection failed"));
    failAndSleep(RETRY_SLEEP_SECONDS);
  }
  bool caOk = fetchCa(settings);
  loadSettings(settings);  // fetchCa stored the CA
  if (!caOk) {
    Serial.println(F("The server certificate cannot be checked"));
    failAndSleep(RETRY_SLEEP_SECONDS);
  }
  if (!isActive(settings)) waitForConfirmation(settings);

  String currentHash = loadHash();
  CheckinResult result = checkin(settings, currentHash);
  if (!result.ok && result.httpCode <= 0 && settings.server2.length()) {
    // Connection error: the second server address is worth a try.
    Serial.println(F("Trying the second server"));
    settings.server = settings.server2;
    result = checkin(settings, currentHash);
    if (result.ok) savePrimaryServer(settings.server2);
  }
  if (!result.ok) failAndSleep(RETRY_SLEEP_SECONDS);
  saveFailCount(0);  // the device is back

  // The server announces a pending image even next to an update.
  bool imageWanted = result.hash.length() > 0 && result.hash != currentHash;

  switch (result.action) {
    case Action::Ota:
      Serial.printf("Action: ota to %s\n", result.fw.c_str());
      if (otaInstall(settings, result.fw, result.sha256, result.size)) {
        delay(200);
        ESP.restart();  // starts the new firmware, which checks in again
      }
      // Update skipped or failed: still refresh the display if needed.
      if (imageWanted) updateImage(settings, imageBuffer);
      break;
    case Action::Image:
      Serial.printf("Action: image (desired %s)\n", result.hash.c_str());
      updateImage(settings, imageBuffer);
      break;
    case Action::Deactivated:
      Serial.println(F("Action: deactivated"));
      break;
    case Action::None:
      Serial.println(F("Action: none"));
      break;
  }

  otaMarkGood();  // a freshly installed firmware is confirmed here
  sleepFor(result.sleepSeconds);
}

void loop() {}
