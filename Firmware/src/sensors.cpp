#include "sensors.h"
#include <Wire.h>
#include <INA226.h>

// ---- Adjust these for your shunt and range ----
#ifndef INA226_I2C_ADDR
#define INA226_I2C_ADDR 0x40
#endif
#ifndef INA226_SHUNT_OHMS
#define INA226_SHUNT_OHMS 0.010f
#endif
#ifndef INA226_MAX_CURRENT_A
#define INA226_MAX_CURRENT_A 3.0f
#endif

static INA226 ina(INA226_I2C_ADDR);

void sensors_init() {
  Serial.println("[SENSORS] Initializing INA226...");
  Wire.begin();
  
  if (ina.begin()) {
    Serial.println("[SENSORS] INA226 initialized successfully");
  } else {
    Serial.println("[SENSORS] ERROR: INA226 initialization failed!");
    return;
  }
  
  // Absolute maximum accuracy configuration - ignore speed completely
  ina.setAverage(INA226_128_SAMPLES);  // Maximum possible averaging (128 samples)
  ina.setBusVoltageConversionTime(INA226_1100_us);   // Longest conversion for best accuracy
  ina.setShuntVoltageConversionTime(INA226_1100_us); // Longest conversion for best accuracy
  // mandatory calibration so getCurrent()/getPower() work
  ina.setMaxCurrentShunt(INA226_MAX_CURRENT_A, INA226_SHUNT_OHMS, true);
  // default mode is Shunt+Bus continuous
  
  Serial.print("[SENSORS] Configuration: shunt="); Serial.print(INA226_SHUNT_OHMS, 6);
  Serial.print(" ohms, max current="); Serial.print(INA226_MAX_CURRENT_A, 1);
  Serial.print(" A, I2C addr=0x"); Serial.println(INA226_I2C_ADDR, HEX);
}

void sensors_read(float &busV, float &shuntV, float &currentA, float &powerW) {
  busV     = ina.getBusVoltage();     // volts
  shuntV   = ina.getShuntVoltage();   // volts
  currentA = ina.getCurrent();        // amps
  powerW   = ina.getPower();          // watts
  
  // Debug output
  Serial.print("[SENSORS] busV="); Serial.print(busV, 6);
  Serial.print(", shuntV="); Serial.print(shuntV, 9);
  Serial.print(", currentA="); Serial.print(currentA, 6);
  Serial.print(", powerW="); Serial.print(powerW, 6);
  Serial.println();
}
