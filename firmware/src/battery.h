// SPDX-License-Identifier: GPL-3.0-or-later
// Battery voltage of the display.
#pragma once

// Measured battery voltage in millivolts, or -1 if this board has no measurement.
// The value is the average of a few samples, multiplied by BATT_DIVIDER and BATT_SCALE.
int batteryMillivolts();
