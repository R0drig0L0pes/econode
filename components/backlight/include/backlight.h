/**
 * @file backlight.h
 * @brief TFT backlight brightness from the potentiometer (RF6).
 *
 * A low-priority task reads the potentiometer (ADC one-shot) and sets the PWM duty of
 * the LIT pin: every 100 ms while the knob is being turned, every 1 s when it is still. Small changes are ignored (hysteresis) and the backlight is
 * switched off at the bottom of the range, which also saves ~25 mA (RF11).
 * The current level is published in status (brightness).
 */
#pragma once

#include "esp_err.h"

esp_err_t backlight_start(void);
