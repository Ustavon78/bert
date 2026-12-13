// SPDX-License-Identifier: GPL-3.0-or-later
// Setup access point: change WiFi and server without a laptop.
#pragma once

// Starts a hidden access point "bert-<id>" with the setup code as WPA2 password.
// The page at 192.168.4.1 saves the new WiFi settings and restarts the device.
// Stops after SETUP_AP_TIMEOUT_MS. Call it from the serial console ("setup-wlan").
void runSetupAp();
