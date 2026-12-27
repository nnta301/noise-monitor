#pragma once

// Copy to config.local.h (ignored). Confirm hardware before setting this true.
#ifndef NOISE_HARDWARE_CONFIRMED
#define NOISE_HARDWARE_CONFIRMED false
#endif
#define NOISE_WIFI_SSID ""
#define NOISE_WIFI_PASSWORD ""
#define NOISE_ENDPOINT "http://192.0.2.1:8000/api/v1/telemetry"
// For HTTPS, use an https:// endpoint and copy deploy/secrets/noise_ca.h here:
// #include "noise_ca.local.h"
#define NOISE_DEVICE_KEY ""
#define NOISE_TIMEZONE "Asia/Ho_Chi_Minh"
// Example for classic ESP32 only: ADC1 remains available with Wi-Fi active.
#define NOISE_ADC_PIN 34
#define NOISE_SAMPLE_PERIOD_US 2000
#define NOISE_CLIP_LOW 0
#define NOISE_CLIP_HIGH 4095
// Alert LED: DAC pin 25 or 26 (-1 disables it) and brightness 0-255.
#define NOISE_LED_PIN 25
#define NOISE_LED_LEVEL 170
// Provisional threshold in relative ADC units; calibrate it at the final position.
#define NOISE_ALERT_MEDIAN 65
// When true, the device measures the background for 2 minutes after power-up and sets
// the threshold from it. NOISE_ALERT_MEDIAN is used until that measurement succeeds.
#define NOISE_ALERT_AUTO false
