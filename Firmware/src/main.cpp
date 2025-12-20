#include <Arduino.h>
#include "indicator.h"
#include "config_store.h"
#include "sensors.h"
#include "net_mgr.h"
#include "web_ui.h"
#include "mqtt_mgr.h"
#include "pwm_ctrl.h"

void setup() {
  Serial.begin(115200);
  while (!Serial && millis() < 1500) {}

  indicator_init();
  indicator_set_booting();

  // Load config first, then initialize PWM
  Serial.println("[MAIN] Loading configuration...");
  if (!config_load()) {
    Serial.println("[MAIN] No valid config found, setting defaults");
    config_set_defaults();
    config_save();
  } else {
    Serial.println("[MAIN] Config loaded successfully");
  }
  
  Serial.println("[MAIN] Initializing PWM...");
  pwm_init();                        // sets 10-bit resolution, output pin, default PWM
  pwm_apply(cfg.pwmDefault);

  sensors_init();                    // INA226

  net_begin();                       // W5500 (DHCP/static from cfg)
  Serial.print("MAC: "); Serial.println(config_get_mac_string());
  Serial.print("MQTT Client ID: "); Serial.println(config_get_mqtt_client_id());
  Serial.print("IP: "); Serial.println(net_local_ip_str());

  web_init();                        // HTTP routes/UI
  mqtt_init();                       // sets server from cfg (if provided)
}

void loop() {
  web_handle();
  mqtt_ensure();

  // Voltage protection - check bus voltage every loop
  static unsigned long lastVoltageCheck = 0;
  if (millis() - lastVoltageCheck >= 50) { // Check every 50ms (20Hz sampling)
    float busV = 0, shuntV = 0, currentA = 0, powerW = 0;
    sensors_read(busV, shuntV, currentA, powerW);
    
    // Safety protection: if bus voltage < 10V, set PWM to 0
    if (busV < 10.0f && busV > 0.1f) { // > 0.1V to avoid false triggers when sensor not connected
      pwm_apply(0);
      Serial.print("[PROTECTION] Bus voltage too low: ");
      Serial.print(busV, 3);
      Serial.println("V - PWM set to 0 for MOSFET protection");
    }
    
    lastVoltageCheck = millis();
  }

  // Indicator state machine
  if (!net_link_ok()) {
    indicator_set_no_link();
  } else if (mqtt_wanted()) {
    if (mqtt_connected()) indicator_set_ok();
    else indicator_set_mqtt_wait();
  } else {
    indicator_set_ok();
  }
}
