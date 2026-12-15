// SPDX-License-Identifier: GPL-3.0-or-later
// Onboarding: get the CA certificate, the device id and the token from the server.
#pragma once

#include <Arduino.h>

#include "settings.h"

enum class EnrollResult { Ok, WrongCode, NetworkError };

// Download the CA certificate from the server. The connection itself is not verified, but the
// answer must match the fingerprint (first 16 hex characters of its SHA-256) from the label.
// Without a CA the device cannot check the server later, so this must succeed for https://.
bool fetchCa(Settings &s);

// Send the one-time code from the label. On success the id and the token are stored.
EnrollResult enrollDevice(Settings &s);

// Ask the server whether an admin has confirmed the device.
// Returns "active", "enrolled", "pending", "invalid" (the server does not know the id)
// or "" when the request failed.
String enrollmentState(const Settings &s);
