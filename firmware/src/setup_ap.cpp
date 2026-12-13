// SPDX-License-Identifier: GPL-3.0-or-later
#include "setup_ap.h"

#include <DNSServer.h>
#include <WebServer.h>
#include <WiFi.h>

#include "config.h"
#include "settings.h"

static WebServer server(80);
static DNSServer dns;
static bool saved = false;
static bool routesReady = false;

static String htmlEscape(const String &text) {
  String out;
  out.reserve(text.length() + 16);
  for (size_t i = 0; i < text.length(); i++) {
    char c = text[i];
    if (c == '&') out += F("&amp;");
    else if (c == '<') out += F("&lt;");
    else if (c == '>') out += F("&gt;");
    else if (c == '"') out += F("&quot;");
    else if (c == '\'') out += F("&#39;");
    else out += c;
  }
  return out;
}

static String page() {
  Settings s;
  loadSettings(s);
  String html;
  html.reserve(1800);
  html += F("<!doctype html><html lang=de><head><meta charset=utf-8>"
            "<meta name=viewport content='width=device-width,initial-scale=1'>"
            "<title>Bert Setup</title><style>"
            "body{font:16px system-ui,sans-serif;margin:24px;max-width:420px;color:#111}"
            "h1{font-size:22px}label{display:block;margin:14px 0 4px}"
            "input{width:100%;padding:8px;font:inherit;box-sizing:border-box;border:1px solid #888}"
            "button{margin-top:18px;padding:10px 16px;font:inherit;background:#111;color:#fff;border:0}"
            ".muted{color:#555;font-size:14px}</style></head><body>"
            "<h1>Bert Setup</h1><p>Gerät ");
  html += htmlEscape(s.id);
  html += F("</p><form method=post action=/save>"
            "<label>WLAN-Name<input name=ssid required value='");
  html += htmlEscape(s.ssid);
  html += F("'></label><label>WLAN-Passwort<input name=pass type=password "
            "placeholder='leer = unverändert'></label><label>Server<input name=server required value='");
  html += htmlEscape(s.server);
  html += F("'></label><button>Speichern und neu starten</button></form>"
            "<p class=muted>Das Gerät startet neu und meldet die Einrichtung in der Verwaltung. "
            "HTTPS braucht das CA-Zertifikat auf dem Gerät; sonst hilft die serielle Konsole. "
            "Bei falschem WLAN ebenfalls die serielle Konsole.</p></body></html>");
  return html;
}

static void handleRoot() {
  server.send(200, "text/html; charset=utf-8", page());
}

static void handleNotFound() {
  // Captive portal: every unknown address shows the setup page.
  server.send(200, "text/html; charset=utf-8", page());
}

static void handleSave() {
  String ssid = server.arg("ssid");
  String pass = server.arg("pass");
  String url = server.arg("server");
  ssid.trim();
  url.trim();
  while (url.endsWith("/")) url.remove(url.length() - 1);

  if (!ssid.length() || ssid.length() > 32 ||
      !(url.startsWith("http://") || url.startsWith("https://"))) {
    server.send(400, "text/html; charset=utf-8",
                "<p>WLAN-Name (max. 32 Zeichen) und Server (http:// oder https://) sind nötig.</p>");
    return;
  }
  if (pass.length() && (pass.length() < 8 || pass.length() > 63)) {
    server.send(400, "text/html; charset=utf-8",
                "<p>Das WLAN-Passwort braucht 8 bis 63 Zeichen.</p>");
    return;
  }
  saveNetworkSettings(ssid, pass, url);
  saved = true;
  server.send(200, "text/html; charset=utf-8",
              "<p>Gespeichert. Das Gerät startet neu.</p>");
  delay(300);  // let the response reach the phone before the access point stops
}

void runSetupAp() {
  Settings s;
  loadSettings(s);
  if (s.setupcode.length() < 8) {
    Serial.println(F("ERROR setup WLAN needs a setup code: set setupcode <8 characters>"));
    return;
  }
  if (!s.id.length()) {
    Serial.println(F("ERROR setup WLAN needs the device id: set id <id>"));
    return;
  }

  saved = false;
  String apName = "bert-" + s.id;
  WiFi.mode(WIFI_AP);
  if (!WiFi.softAP(apName.c_str(), s.setupcode.c_str(), 1, true, 2)) {
    Serial.println(F("ERROR could not start the setup access point"));
    WiFi.mode(WIFI_OFF);
    return;
  }
  dns.start(53, "*", WiFi.softAPIP());
  if (!routesReady) {
    server.on("/", HTTP_GET, handleRoot);
    server.on("/save", HTTP_POST, handleSave);
    server.onNotFound(handleNotFound);
    routesReady = true;
  }
  server.begin();

  Serial.printf("Setup WLAN: %s (hidden), password = setup code, page http://%s\n",
                apName.c_str(), WiFi.softAPIP().toString().c_str());
  Serial.println(F("The access point stops after 10 minutes."));

  unsigned long start = millis();
  while (!saved && millis() - start < SETUP_AP_TIMEOUT_MS) {
    dns.processNextRequest();
    server.handleClient();
    delay(2);
  }

  server.stop();
  dns.stop();
  WiFi.softAPdisconnect(true);
  WiFi.mode(WIFI_OFF);
  if (saved) {
    Serial.println(F("Setup saved, restarting"));
    delay(500);
    ESP.restart();
  }
  Serial.println(F("Setup WLAN stopped (timeout)"));
}
