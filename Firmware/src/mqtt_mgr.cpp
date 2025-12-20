#include "mqtt_mgr.h"
#include "config_store.h"
#include "sensors.h"
#include "pwm_ctrl.h"
#include "utils.h"
#include <Ethernet.h>
#include <PubSubClient.h>
#include <math.h>

static EthernetClient ethClient;
static PubSubClient client(ethClient);
static bool wantMqtt = false;
static unsigned long lastPub = 0;
static const unsigned long PUB_MS = 2000;

// ---- topics (built on connect) ----
static String tBase, tSetPWM, tSetPct, tSetFreq, tPWM, tPct, tFreq, tPower, tBusV, tShuntV, tCurrentA;

static String clientId() {
  // Generate unique client ID from MAC address (which is derived from serial)
  String s = "pwm-mod-";
  String mac = config_get_mac_string();
  // Remove colons and take last 8 characters for shorter ID
  mac.replace(":", "");
  s += mac.substring(mac.length() - 8);
  return s;
}

bool mqtt_wanted()     { return wantMqtt; }
bool mqtt_connected()  { return client.connected(); }

// ---- helpers ----
static void buildTopics() {
  tBase = String(cfg.mqttBaseTopic);
  while (tBase.endsWith("/")) tBase.remove(tBase.length()-1);
  if (tBase.length() == 0) tBase = "metro-m4";

  tSetPWM = tBase + "/set/pwm";
  tSetPct = tBase + "/set/percent";
  tSetFreq = tBase + "/set/frequency";
  tPWM    = tBase + "/pwm";
  tPct    = tBase + "/percent";
  tFreq   = tBase + "/frequency";
  tPower  = tBase + "/power";
  tBusV   = tBase + "/busV";
  tShuntV = tBase + "/shuntV";
  tCurrentA = tBase + "/currentA";
}

// extract first integer found in payload (works for plain "123" or tiny JSON)
static int parseFirstInt(const uint8_t* p, unsigned int len) {
  int sign = 1, have = 0, out = 0;
  for (unsigned int i=0; i<len; ++i) {
    char c = (char)p[i];
    if (!have) { if (c=='-' && i+1<len && isdigit((unsigned char)p[i+1])) { sign=-1; continue; } }
    if (isdigit((unsigned char)c)) { have = 1; out = out*10 + (c-'0'); }
    else if (have) break;
  }
  return have ? sign*out : -1;
}

static void apply_from_value_0_65535(int v) {
  if (v < 0) v = 0;
  if (v > 65535) v = 65535;
  pwm_apply((uint16_t)v);
  // Push immediate telemetry/state
  if (client.connected()) {
    uint16_t pwmVal = pwm_value();
    uint16_t pct = (uint16_t)(((float)pwmVal * 100.0f) / 65535.0f + 0.5f);
    client.publish(tPWM.c_str(), String(pwmVal).c_str(), true);
    client.publish(tPct.c_str(), String(pct).c_str(), true);
    client.publish(tFreq.c_str(), String(pwm_frequency()).c_str(), true);
  }
  lastPub = 0; // force a full publish on next ensure() tick
}

static void apply_from_percent_0_100(int pct) {
  if (pct < 0) pct = 0;
  if (pct > 100) pct = 100;
  int v = (int)((long)pct * 65535L + 50L) / 100L; // round to 16-bit
  apply_from_value_0_65535(v);
}

// ---- publish telemetry (individual topics) ----
static void publishBoth() {
  // Read sensors
  float busV=0, shuntV=0, currentA=0, powerW=0;
  sensors_read(busV, shuntV, currentA, powerW);

  // Publish individual sensor values to separate topics
  char buf[16];
  
  // Bus voltage (V)
  snprintf(buf, sizeof(buf), "%.3f", busV);
  client.publish(tBusV.c_str(), buf);
  
  // Shunt voltage (V) - higher precision
  snprintf(buf, sizeof(buf), "%.6f", shuntV);
  client.publish(tShuntV.c_str(), buf);
  
  // Current (A)
  snprintf(buf, sizeof(buf), "%.3f", currentA);
  client.publish(tCurrentA.c_str(), buf);
  
  // Power (W) - integer watts
  long watts = lroundf(powerW);
  snprintf(buf, sizeof(buf), "%ld", watts);
  client.publish(tPower.c_str(), buf);

  // PWM value (0..65535) - retained
  String sPWM = String(pwm_value());
  client.publish(tPWM.c_str(), sPWM.c_str(), true);
  
  // Percentage (0..100) - retained
  uint16_t pwmVal = pwm_value();
  uint16_t pct = (uint16_t)(((float)pwmVal * 100.0f) / 65535.0f + 0.5f);
  String sPct = String(pct);
  client.publish(tPct.c_str(), sPct.c_str(), true);
  
  // Frequency (Hz) - retained
  String sFreq = String(pwm_frequency());
  client.publish(tFreq.c_str(), sFreq.c_str(), true);
  Serial.print("[MQTT] Published PWM: ");
  Serial.print(sPWM);
  Serial.print(", Percent: ");
  Serial.print(sPct);
  Serial.print("%, Frequency: ");
  Serial.print(sFreq);
  Serial.println(" Hz");
}

void mqtt_init() {
  wantMqtt = strlen(cfg.mqttBroker) > 0;
  if (!wantMqtt) return;

  client.setServer(cfg.mqttBroker, cfg.mqttPort == 0 ? 1883 : cfg.mqttPort);
  client.setCallback([](char* topic, uint8_t* payload, unsigned int length){
    // Route commands
    if (strcmp(topic, tSetPWM.c_str()) == 0) {
      int v = parseFirstInt(payload, length);
      if (v >= 0) apply_from_value_0_65535(v);
    } else if (strcmp(topic, tSetPct.c_str()) == 0) {
      int pct = parseFirstInt(payload, length);
      if (pct >= 0) apply_from_percent_0_100(pct);
    } else if (strcmp(topic, tSetFreq.c_str()) == 0) {
      int freq = parseFirstInt(payload, length);
      if (freq >= 1 && freq <= 50000) {
        cfg.pwmFrequency = freq;
        pwm_set_frequency(freq);
        config_save();
        // Publish the new frequency immediately
        String sFreq = String(freq);
        client.publish(tFreq.c_str(), sFreq.c_str(), true);
        Serial.print("[MQTT] Frequency set to ");
        Serial.print(freq);
        Serial.print(" Hz and published to topic: ");
        Serial.println(tFreq);
      }
    }
  });
}

void mqtt_publish_now() {
  if (!wantMqtt || !client.connected()) return;
  publishBoth();
  lastPub = millis();
}

void mqtt_ensure() {
  if (!wantMqtt) return;

  if (!client.connected()) {
    // (Re)build topics in case base changed
    buildTopics();
    if (client.connect(clientId().c_str())) {
      // subscribe to command topics
      client.subscribe(tSetPWM.c_str());
      client.subscribe(tSetPct.c_str());
      client.subscribe(tSetFreq.c_str());
      // publish initial state right away
      publishBoth();
      lastPub = millis();
    }
  }

  if (client.connected()) {
    if (millis() - lastPub >= PUB_MS) {
      publishBoth();
      lastPub = millis();
    }
    client.loop();
  }
}
