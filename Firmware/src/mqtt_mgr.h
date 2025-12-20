#pragma once
#include <Arduino.h>

void mqtt_init();
void mqtt_loop();
void mqtt_ensure();
bool mqtt_connected();
bool mqtt_wanted();
void mqtt_publish_now();   // optional: forces immediate publish
