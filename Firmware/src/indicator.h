#pragma once
#include <Arduino.h>

#ifndef NEOPIXEL_PIN
#define NEOPIXEL_PIN PIN_NEOPIXEL
#endif
#ifndef NEOPIXEL_COUNT
#define NEOPIXEL_COUNT 1
#endif

void indicator_init();
void indicator_set_booting();
void indicator_set_no_link();
void indicator_set_mqtt_wait();
void indicator_set_ok();
