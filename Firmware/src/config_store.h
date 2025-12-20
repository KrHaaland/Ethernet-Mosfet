#pragma once
#include <Arduino.h>

struct Config {
  char     magic[8];        // "CFGv1.1"
  uint8_t  version;         // 2
  bool     dhcp;
  uint8_t  ip[4];
  uint8_t  gateway[4];
  uint8_t  subnet[4];
  uint8_t  mac[6];
  char     mqttBroker[64];
  uint16_t mqttPort;
  char     mqttBaseTopic[64];  // base (e.g., "pwm-module")
  uint16_t pwmDefault;         // 0..1023
  uint32_t pwmFrequency;       // PWM frequency in Hz (1-50000)
  uint32_t crc32;
} __attribute__((packed));

extern Config cfg;

bool     config_load();
void     config_save();
void     config_set_defaults();
String   config_get_mac_string();
void     config_regenerate_mac();
String   config_get_mqtt_client_id();
