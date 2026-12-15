// SPDX-License-Identifier: GPL-3.0-or-later
#include "enroll.h"

#include <ArduinoJson.h>
#include <HTTPClient.h>

#include "config.h"
#include "net.h"

static bool isBase64Certificate(const String &value) {
  if (value.length() < 200 || value.length() > 1400) return false;
  for (size_t i = 0; i < value.length(); i++) {
    char c = value[i];
    if (!isalnum((unsigned char)c) && c != '+' && c != '/' && c != '=') return false;
  }
  return true;
}

bool fetchCa(Settings &s) {
  if (!s.server.startsWith("https://")) return true;  // plain HTTP needs no CA
  if (s.ca.length()) {
    // A new label can bring a new CA (for example after 'epaper certs --new-ca'). Then the stored
    // certificate no longer matches the fingerprint and is downloaded again.
    String storedPin = sha256Hex(s.ca).substring(0, 16);
    String wantedPin = s.pin;
    wantedPin.toLowerCase();
    if (s.pin.length() != 16 || storedPin == wantedPin) return true;
    Serial.println(F("The stored CA does not match the label, loading it again"));
    s.ca = "";
  }

  if (s.pin.length() != 16) {
    Serial.println(F("No CA and no fingerprint from the label: cannot verify https"));
    return false;
  }
  HTTPClient http;
  http.setTimeout(HTTP_TIMEOUT_MS);
  WiFiClient *client = pinnedClient();  // unverified, the fingerprint below is the check
  if (!http.begin(*client, s.server + "/api/ca")) {
    Serial.println(F("CA download: invalid server URL"));
    return false;
  }
  int code = http.GET();
  String body = code == 200 ? http.getString() : String("");
  http.end();
  body.trim();
  if (code != 200) {
    Serial.printf("CA download: HTTP %d\n", code);
    return false;
  }
  if (!isBase64Certificate(body)) {
    Serial.println(F("CA download: the answer is not a base64 certificate"));
    return false;
  }
  String expected = s.pin;
  expected.toLowerCase();
  if (sha256Hex(body).substring(0, 16) != expected) {
    Serial.println(F("CA download: fingerprint does not match the label, refused"));
    return false;
  }
  s.ca = body;
  saveCa(body);
  Serial.println(F("CA downloaded and checked"));
  return true;
}

EnrollResult enrollDevice(Settings &s) {
  if (s.enrollcode.length() < 4) {
    Serial.println(F("No enroll code from the label"));
    return EnrollResult::WrongCode;
  }
  WiFiClient *client = netClient(s);
  if (!client) return EnrollResult::NetworkError;
  HTTPClient http;
  http.setTimeout(HTTP_TIMEOUT_MS);
  if (!http.begin(*client, s.server + "/api/enroll")) {
    Serial.println(F("enroll: invalid server URL"));
    return EnrollResult::NetworkError;
  }
  http.addHeader("Content-Type", "application/json");

  JsonDocument body;
  body["code"] = s.enrollcode;
  body["fw"] = FW_VERSION;
  body["board"] = BOARD_NAME;
  String payload;
  serializeJson(body, payload);

  int code = http.POST(payload);
  String answer = http.getString();
  http.end();

  if (code == 404) {
    Serial.println(F("enroll: the code is unknown or already used"));
    return EnrollResult::WrongCode;
  }
  if (code != 201) {
    Serial.printf("enroll: HTTP %d\n", code);
    return EnrollResult::NetworkError;
  }
  JsonDocument parsed;
  if (deserializeJson(parsed, answer)) {
    Serial.println(F("enroll: bad JSON"));
    return EnrollResult::NetworkError;
  }
  String id = parsed["id"] | "";
  String token = parsed["token"] | "";
  if (!id.length() || !token.length()) {
    Serial.println(F("enroll: the answer has no id or token"));
    return EnrollResult::NetworkError;
  }
  saveEnrollment(id, token, "enrolled");
  saveHash("");          // a new device has not drawn any image yet
  clearSetupPending();   // that was the onboarding, not an unexpected setup change
  s.id = id;
  s.token = token;
  s.state = "enrolled";
  s.enrollcode = "";
  Serial.printf("Enrolled as %s, waiting for the confirmation\n", id.c_str());
  return EnrollResult::Ok;
}

String enrollmentState(const Settings &s) {
  if (!s.id.length() || !s.token.length()) return "";
  WiFiClient *client = netClient(s);
  if (!client) return "";
  HTTPClient http;
  http.setTimeout(HTTP_TIMEOUT_MS);
  if (!http.begin(*client, s.server + "/api/enroll/status")) return "";
  http.addHeader("X-Device-Id", s.id);
  http.addHeader("X-Token", s.token);
  int code = http.GET();
  String answer = code == 200 ? http.getString() : String("");
  http.end();
  if (code == 401) {
    Serial.println(F("enroll status: the server does not know this device"));
    return "invalid";
  }
  if (code != 200) {
    Serial.printf("enroll status: HTTP %d\n", code);
    return "";
  }
  JsonDocument parsed;
  if (deserializeJson(parsed, answer)) return "";
  return parsed["state"] | "";
}
