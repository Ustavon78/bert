// SPDX-License-Identifier: GPL-3.0-or-later
// Persistent settings (NVS flash) and the serial setup console.
#pragma once

#include <Arduino.h>

struct Settings {
  String ssid;       // WLAN slot 1
  String pass;
  String ssid2;      // WLAN slot 2 (optional backup)
  String pass2;
  String server;     // base URL without trailing slash, e.g. https://192.168.1.131
  String server2;    // second server address (optional backup)
  String id;         // device id, comes from the server at enrollment
  String token;      // device token, comes from the server at enrollment
  String ca;         // CA certificate of the server (DER as base64, one line), needed for https://
  String setupcode;  // WPA2 password of the setup access point
  String enrollcode; // code from the label (setup page or console), valid until the confirmation
  String pin;        // first 16 hex characters of the CA SHA-256, from the label
  String state;      // "" (old devices) | enrolled | active
};

void loadSettings(Settings &s);
// Everything for normal operation, including the confirmation by the admin.
bool settingsComplete(const Settings &s);
// Enough settings to leave the setup WLAN alone (WLAN name and server).
bool isConfigured(const Settings &s);
// Old devices have no state; they count as active.
bool isActive(const Settings &s);

// Hash of the image currently shown on the display ("" = unknown).
String loadHash();
void saveHash(const String &hash);

// Serial console to enter the settings. Runs for a short window; with
// stayUntilComplete = true it waits until all settings are present.
void runSerialSetup(bool stayUntilComplete);

// True after settings were changed on the device (console or setup page). The next check-in
// reports this to the admin page once, so that an unexpected setup is noticed.
bool setupPending();
void clearSetupPending();

// Save the data from the setup page. Empty passwords keep the old ones.
void saveSetupFields(const Settings &s);
void saveCa(const String &ca);
void savePrimaryServer(const String &url);
void saveEnrollment(const String &id, const String &token, const String &state);
void saveEnrollmentState(const String &state);
// Forget id, token, state, enroll code and image hash (the device is unknown to the server).
void clearEnrollment();
// Forget only the code from the label (the device keeps its id and token).
void clearEnrollCode();

// Counts wake-ups that failed since the last success. Used to open the setup WLAN after
// repeated failures, so that no display is ever locked out.
int loadFailCount();
void saveFailCount(int count);
