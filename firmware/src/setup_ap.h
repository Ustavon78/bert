// SPDX-License-Identifier: GPL-3.0-or-later
// Setup access point (on the display itself, not in the school network).
#pragma once

// Opens the access point "bert-<id>" (or "bert-setup" without an id).
// Password: the setup code when one is stored, otherwise the network is open.
// The page at 192.168.4.1 takes the data from the QR code of the label, or by hand.
// onboarding = true: 10 minutes. false (fallback): 15 minutes. The device restarts after saving.
void runSetupAp(bool onboarding);

// True if the BOOT button was pressed SETUP_BUTTON_PRESSES times shortly after power-on.
// That opens the setup access point even when the settings look complete.
bool setupButtonPressed();
