// SPDX-License-Identifier: GPL-3.0-or-later
// Network client for the server: plain HTTP or HTTPS with the school's own CA.
#pragma once

#include <WiFiClient.h>

#include "settings.h"

// The display has no reliable clock. Certificates are checked against the date, so the clock is
// set to the build date of the firmware if it is earlier (the certificates created by
// make_certs.py are valid from 2020 on purpose). Call once at the start.
void clockInit();

// The client for the server from the settings: TLS with the stored CA certificate for
// https://, a plain client for http://. Returns nullptr if https:// is configured without a CA
// (without a CA the connection would not be verified, that is never allowed).
WiFiClient *netClient(const Settings &s);

// TLS client without a certificate check. Only for the one download of the CA certificate,
// which is then checked against the fingerprint from the label (see enroll.cpp).
WiFiClient *pinnedClient();

// First 8 hex characters of the SHA-256 of a text. Used to compare the stored CA with the
// file ca.b64 on the server:  sha256sum certs/public/ca.b64 | cut -c1-8
String sha256Prefix(const String &text);

// The complete SHA-256 of a text as 64 lower case hex characters.
String sha256Hex(const String &text);
