#pragma once
#include <Arduino.h>

#ifndef W5500_CS_PIN
#define W5500_CS_PIN 6
#endif
#ifndef W5500_RST_PIN
#define W5500_RST_PIN 4   // set to -1 if not used
#endif

void   net_begin();
bool   net_link_ok();
String net_local_ip_str();
bool   pwm_enabled();
