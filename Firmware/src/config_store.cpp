#include "config_store.h"
#include <FlashStorage_SAMD.h>
#include "utils.h"
#include <string.h>

// Generate MAC address from MCU serial number
static void generate_mac_from_serial(uint8_t* mac) {
  // Get the unique device ID from SAMD51
  volatile uint32_t* ptr1 = (volatile uint32_t*)0x008061FC; // SERIAL[0]
  volatile uint32_t* ptr2 = (volatile uint32_t*)0x00806010; // SERIAL[1] 
  volatile uint32_t* ptr3 = (volatile uint32_t*)0x00806014; // SERIAL[2]
  
  uint32_t serial1 = *ptr1;
  uint32_t serial2 = *ptr2;
  uint32_t serial3 = *ptr3;
  
  // Use the serial numbers to generate a deterministic MAC
  // Format: 02:XX:XX:XX:XX:XX (locally administered, unicast)
  mac[0] = 0x02; // Locally administered, unicast
  mac[1] = (serial1 >> 8) & 0xFF;
  mac[2] = (serial1 >> 16) & 0xFF;
  mac[3] = (serial2 >> 8) & 0xFF;
  mac[4] = (serial2 >> 16) & 0xFF;
  mac[5] = (serial3 >> 8) & 0xFF;
}

FlashStorage(config_flash, Config);
Config cfg;

static uint32_t compute_crc(Config &c) {
  uint32_t save = c.crc32;
  c.crc32 = 0;
  uint32_t crc = utils_crc32(reinterpret_cast<const uint8_t*>(&c), sizeof(Config));
  c.crc32 = save;
  return crc;
}

bool config_load() {
  config_flash.read(cfg);
  
  // Check for valid config
  if (memcmp(cfg.magic, "CFGv1.0", 8) == 0 && cfg.version == 1) {
    // Old config version - migrate to new version
    Serial.println("[CONFIG] Migrating from v1.0 to v1.1");
    cfg.pwmFrequency = 1000; // Set default frequency for migrated config
    cfg.version = 2;
    memcpy(cfg.magic, "CFGv1.1", 8);
    config_save(); // Save migrated config
    return true;
  }
  
  if (memcmp(cfg.magic, "CFGv1.1", 8) != 0 || cfg.version != 2) return false;
  return cfg.crc32 == compute_crc(cfg);
}

void config_save() {
  cfg.version = 2;
  memcpy(cfg.magic, "CFGv1.1", 8);
  cfg.crc32 = 0;
  cfg.crc32 = utils_crc32(reinterpret_cast<const uint8_t*>(&cfg), sizeof(Config));
  config_flash.write(cfg);
}

void config_set_defaults() {
  memset(&cfg, 0, sizeof(cfg));
  memcpy(cfg.magic, "CFGv1.1", 8);
  cfg.version = 2;
  cfg.dhcp = true;
  cfg.ip[0]=192; cfg.ip[1]=168; cfg.ip[2]=1;   cfg.ip[3]=222;
  cfg.gateway[0]=192; cfg.gateway[1]=168; cfg.gateway[2]=1; cfg.gateway[3]=1;
  cfg.subnet[0]=255; cfg.subnet[1]=255; cfg.subnet[2]=255; cfg.subnet[3]=0;
  
  // Generate MAC address from MCU serial number
  generate_mac_from_serial(cfg.mac);
  
  strlcpy(cfg.mqttBroker, "", sizeof(cfg.mqttBroker));
  cfg.mqttPort = 1883;
  
  // Generate unique MQTT base topic from MAC address
  String mac = config_get_mac_string();
  mac.replace(":", "");
  String topic = "pwm-mod-" + mac.substring(mac.length() - 6); // Use last 6 chars
  strlcpy(cfg.mqttBaseTopic, topic.c_str(), sizeof(cfg.mqttBaseTopic));
  cfg.pwmDefault = 0; // 0% duty cycle (0/65535)
  cfg.pwmFrequency = 1000; // Default 1kHz
  config_save();
}

// Function to get MAC address as string for debugging
String config_get_mac_string() {
  String macStr = "";
  for (int i = 0; i < 6; i++) {
    if (i > 0) macStr += ":";
    if (cfg.mac[i] < 16) macStr += "0";
    macStr += String(cfg.mac[i], HEX);
  }
  macStr.toUpperCase();
  return macStr;
}

// Function to regenerate MAC address from serial (useful for testing)
void config_regenerate_mac() {
  generate_mac_from_serial(cfg.mac);
  config_save();
}

// Function to get MQTT client ID (for debugging)
String config_get_mqtt_client_id() {
  String s = "pwm-mod-";
  String mac = config_get_mac_string();
  mac.replace(":", "");
  s += mac.substring(mac.length() - 8);
  return s;
}
