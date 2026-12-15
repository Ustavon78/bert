// SPDX-License-Identifier: GPL-3.0-or-later
#include "setup_ap.h"

#include <DNSServer.h>
#include <WebServer.h>
#include <WiFi.h>

#include "config.h"
#include "display.h"
#include "ota.h"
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

static bool isHexText(const String &value) {
  if (!value.length()) return false;
  for (size_t i = 0; i < value.length(); i++) {
    if (!isxdigit((unsigned char)value[i])) return false;
  }
  return true;
}

// The page is small on purpose: one column, big fields, the QR does the typing.
static String page(const Settings &s, const String &message) {
  String html;
  html.reserve(9000);
  html += F(R"html(<!doctype html><html lang="de"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Bert einrichten</title><style>
:root{color-scheme:light}
body{font:16px/1.45 system-ui,sans-serif;margin:0;background:#f4f4f4;color:#111}
main{max-width:520px;margin:0 auto;padding:20px 16px 40px}
h1{font-size:22px;margin:0 0 2px}
.lead{color:#555;margin:0 0 14px}
fieldset{background:#fff;border:1px solid #c8c8c8;padding:12px;margin:0 0 12px}
legend{font-size:13px;padding:0 6px;color:#333}
label{display:block;font-size:13px;margin:10px 0 3px}
input{width:100%;padding:10px;font:inherit;border:1px solid #8f8f8f;box-sizing:border-box;background:#fff}
button{margin-top:14px;width:100%;padding:12px;font:inherit;background:#111;color:#fff;border:0}
details{background:#fff;border:1px solid #c8c8c8;padding:10px 12px;margin:0 0 12px}
summary{cursor:pointer;font-size:14px}
textarea{width:100%;min-height:70px;font:13px ui-monospace,monospace;box-sizing:border-box;margin-top:8px}
.ok{background:#111;color:#fff;padding:9px 11px;font-size:14px;margin:0 0 12px}
.note{background:#fff;border:1px solid #c8c8c8;border-left:6px solid #111;padding:9px 11px;font-size:14px;margin:0 0 12px}
.small{font-size:13px;color:#555}
</style></head><body><main>
<h1>Bert einrichten</h1>
<p class="lead">)html");
  html += s.id.length() ? ("Gerät " + s.id) : String(F("Neues Gerät"));
  html += F(R"html(</p>
<p id="read" class="ok" hidden>Etikett gelesen. WLAN und Server prüfen, dann speichern.</p>
)html");
  if (message.length()) {
    html += F("<p class=\"note\">");
    html += htmlEscape(message);
    html += F("</p>");
  }
  html += F(R"html(<form method="post" action="/save">
<fieldset><legend>WLAN</legend>
<label for="ssid">Name</label><input id="ssid" name="ssid" maxlength="32" required value=")html");
  html += htmlEscape(s.ssid);
  html += F(R"html(">
<label for="pass">Passwort</label><input id="pass" name="pass" type="password" maxlength="63" placeholder="leer = unverändert">
</fieldset>
<fieldset><legend>Server</legend>
<label for="server">Adresse</label><input id="server" name="server" required value=")html");
  html += htmlEscape(s.server);
  html += F(R"html(">
</fieldset>
<details id="advanced"><summary>Weitere Angaben</summary>
<label for="code">Code vom Etikett (8 Zeichen)</label><input id="code" name="code" maxlength="16" value=")html");
  html += htmlEscape(s.enrollcode);
  html += F(R"html(" placeholder="kommt aus dem QR-Code">
<label for="ssid2">WLAN 2 (Name)</label><input id="ssid2" name="ssid2" maxlength="32" value=")html");
  html += htmlEscape(s.ssid2);
  html += F(R"html(">
<label for="pass2">WLAN 2 (Passwort)</label><input id="pass2" name="pass2" type="password" maxlength="63" placeholder="leer = unverändert">
<label for="server2">Server 2</label><input id="server2" name="server2" value=")html");
  html += htmlEscape(s.server2);
  html += F(R"html(">
<label for="ap">Passwort für dieses Einrichtungs-WLAN (8 bis 32 Zeichen)</label>
<input id="ap" name="ap" maxlength="32" placeholder="leer = unverändert">
</details>
<input type="hidden" name="pin" id="pin" value=")html");
  html += htmlEscape(s.pin);
  html += F(R"html(">
<button type="submit">Speichern und neu starten</button>
</form>
<details><summary>Etikett-Text einfügen (wenn der QR-Code nicht geht)</summary>
<textarea id="paste" placeholder="http://192.168.4.1/#d=..."></textarea>
<button type="button" id="apply">Übernehmen</button>
</details>
<p class="small">Ohne Etikett bleibt das Gerät in der Einrichtung: Es braucht den Code vom Etikett.
Der Fingerabdruck für HTTPS kommt ebenfalls vom Etikett; ohne ihn hilft nur die serielle Konsole.
Das Einrichtungs-WLAN endet nach 10 Minuten. Ein neuer Versuch: BOOT dreimal kurz drücken.</p>
</main>
<script>
(function(){
  function byId(x){return document.getElementById(x);}
  function decode(text){
    var s=text.replace(/-/g,"+").replace(/_/g,"/");
    while(s.length%4){s+="=";}
    var bin=atob(s), bytes=new Uint8Array(bin.length);
    for(var i=0;i<bin.length;i++){bytes[i]=bin.charCodeAt(i);}
    return new TextDecoder().decode(bytes);
  }
  function set(name,value){
    var field=byId(name);
    if(field&&value!==undefined&&value!==null&&value!==""){field.value=value;}
  }
  function fill(data){
    set("ssid",data.s);set("pass",data.p);set("ssid2",data.s2);set("pass2",data.p2);
    set("server",data.u);set("server2",data.u2);set("code",data.c);set("pin",data.f);set("ap",data.a);
    if(data.c||data.a){byId("read").hidden=false;}
    if(data.s2||data.u2){byId("advanced").open=true;}
  }
  try{
    var params=new URLSearchParams(location.hash.replace(/^#/,""));
    var payload=params.get("d");
    if(payload){fill(JSON.parse(decode(payload)));}
  }catch(e){}
  byId("apply").addEventListener("click",function(){
    var text=(byId("paste").value||"").trim();
    if(!text){return;}
    var index=text.indexOf("#d=");
    if(index>=0){text=text.slice(index+3);}
    try{fill(JSON.parse(decode(text)));}catch(e){alert("Das ist kein gültiger Etikett-Text.");}
  });
})();
</script>
</body></html>
)html");
  return html;
}

static void sendPage(int code, const String &html) {
  server.send(code, "text/html; charset=utf-8", html);
}

static void handleRoot() {
  Settings s;
  loadSettings(s);
  sendPage(200, page(s, ""));
}

static void handleNotFound() {
  // Captive portal: every unknown address shows the setup page.
  Settings s;
  loadSettings(s);
  sendPage(200, page(s, ""));
}

static String trimUrl(String url) {
  url.trim();
  while (url.endsWith("/")) url.remove(url.length() - 1);
  return url;
}

static void handleSave() {
  Settings s;
  loadSettings(s);

  String ssid = server.arg("ssid");
  String pass = server.arg("pass");
  String ssid2 = server.arg("ssid2");
  String pass2 = server.arg("pass2");
  String url = trimUrl(server.arg("server"));
  String url2 = trimUrl(server.arg("server2"));
  String code = server.arg("code");
  String pin = server.arg("pin");
  String ap = server.arg("ap");
  ssid.trim();
  ssid2.trim();
  code.trim();
  code.toUpperCase();
  pin.trim();
  pin.toLowerCase();
  ap.trim();

  String error;
  if (!ssid.length() || ssid.length() > 32) {
    error = F("Der WLAN-Name fehlt (max. 32 Zeichen).");
  } else if (pass.length() && (pass.length() < 8 || pass.length() > 63)) {
    error = F("Das WLAN-Passwort braucht 8 bis 63 Zeichen. Leer heißt: unverändert.");
  } else if (pass2.length() && (pass2.length() < 8 || pass2.length() > 63)) {
    error = F("Das Passwort von WLAN 2 braucht 8 bis 63 Zeichen. Leer heißt: unverändert.");
  } else if (ssid2.length() > 32) {
    error = F("Der Name von WLAN 2 ist zu lang (max. 32 Zeichen).");
  } else if (!url.startsWith("http://") && !url.startsWith("https://")) {
    error = F("Der Server muss mit http:// oder https:// beginnen.");
  } else if (url2.length() && !url2.startsWith("http://") && !url2.startsWith("https://")) {
    error = F("Server 2 muss mit http:// oder https:// beginnen.");
  } else if (code.length() && (code.length() < 4 || code.length() > 16)) {
    error = F("Der Code vom Etikett ist ungültig.");
  } else if (pin.length() && !(pin.length() == 16 && isHexText(pin))) {
    error = F("Der Fingerabdruck vom Etikett ist ungültig.");
  } else if (ap.length() && (ap.length() < 8 || ap.length() > 32)) {
    error = F("Das Passwort für das Einrichtungs-WLAN braucht 8 bis 32 Zeichen.");
  }
  if (error.length()) {
    sendPage(400, page(s, error));
    return;
  }

  s.ssid = ssid;
  s.pass = pass;
  s.ssid2 = ssid2;
  s.pass2 = pass2;
  s.server = url;
  s.server2 = url2;
  s.enrollcode = code;
  s.pin = pin;
  if (ap.length()) s.setupcode = ap;
  saveSetupFields(s);
  saveFailCount(0);  // a fresh start after the setup

  saved = true;
  sendPage(200, page(s, "Gespeichert. Das Gerät startet neu und meldet sich am Server."));
  delay(400);  // let the answer reach the phone before the access point stops
}

static void setupScreen(const String &apName, const String &password) {
#if SETUP_SCREEN
  String second = password.length() ? ("Passwort: " + password) : String(F("offen, ohne Passwort"));
  displayMessage(F("Bert einrichten"), apName, second, "http://" + WiFi.softAPIP().toString());
#endif
}

void runSetupAp(bool onboarding) {
  Settings s;
  loadSettings(s);
  saved = false;

  String apName = s.id.length() ? "bert-" + s.id : String(F("bert-setup"));
  const char *password = s.setupcode.length() >= 8 ? s.setupcode.c_str() : nullptr;

  WiFi.mode(WIFI_AP);
  if (!WiFi.softAP(apName.c_str(), password, 1, false, 4)) {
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

  Serial.printf("Setup WLAN: %s (%s), page http://%s\n", apName.c_str(),
                password ? "WPA2 with the setup code" : "OPEN", WiFi.softAPIP().toString().c_str());
  Serial.println(onboarding ? F("New device: 10 minutes.") : F("Fallback: 15 minutes."));
  setupScreen(apName, password ? String(password) : String(""));

  const unsigned long limit = onboarding ? SETUP_AP_TIMEOUT_MS : SETUP_AP_FAIL_TIMEOUT_MS;
  unsigned long start = millis();
  while (!saved && millis() - start < limit) {
    watchdogFeed();  // the access point can stay open for 10 or 15 minutes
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

bool setupButtonPressed() {
  pinMode(SETUP_BUTTON_GPIO, INPUT_PULLUP);
  int presses = 0;
  bool wasDown = digitalRead(SETUP_BUTTON_GPIO) == LOW;  // held down from flashing: no press
  unsigned long start = millis();
  while (millis() - start < SETUP_BUTTON_WINDOW_MS) {
    bool down = digitalRead(SETUP_BUTTON_GPIO) == LOW;
    if (down && !wasDown) {
      presses++;
      Serial.printf("Setup button pressed (%d of %d)\n", presses, SETUP_BUTTON_PRESSES);
    }
    wasDown = down;
    delay(20);
  }
  return presses >= SETUP_BUTTON_PRESSES;
}
