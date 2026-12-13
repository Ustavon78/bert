// SPDX-License-Identifier: GPL-3.0-or-later
#include "battery.h"

#include <Arduino.h>

#include "config.h"

#define BATTERY_SAMPLES 16

int batteryMillivolts() {
#if PIN_BATT_ADC >= 0
#if PIN_BATT_ADC_EN >= 0
  pinMode(PIN_BATT_ADC_EN, OUTPUT);
  digitalWrite(PIN_BATT_ADC_EN, HIGH);  // powers the divider
  delay(20);                            // let it settle
#endif
  uint32_t sum = 0;
  for (int i = 0; i < BATTERY_SAMPLES; i++) sum += analogReadMilliVolts(PIN_BATT_ADC);
#if PIN_BATT_ADC_EN >= 0
  digitalWrite(PIN_BATT_ADC_EN, LOW);
  pinMode(PIN_BATT_ADC_EN, INPUT);  // off again: no current through the divider
#endif
  float millivolts = (sum / (float)BATTERY_SAMPLES) * BATT_DIVIDER * BATT_SCALE;
  return (int)(millivolts + 0.5f);
#else
  return -1;  // no battery measurement on this board
#endif
}
