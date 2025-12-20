#include "web_ui.h"
#include <Ethernet.h>
#include "config_store.h"
#include "sensors.h"
#include "pwm_ctrl.h"
#include "utils.h"
#include "mqtt_mgr.h"
#include "logo.h"

// ================== version / debug ==================
static EthernetServer server(80);
static const char* FW_TAG = "v1.2.0";
#define WEB_DEBUG 1  // set 0 to silence Serial

// ================== tiny helpers ==================
static inline int hexNib(char ch){ if(ch>='0'&&ch<='9')return ch-'0'; ch|=32; return (ch>='a'&&ch<='f')?10+ch-'a':0; }

static String toLowerCopy(const String &in){ String s=in; s.toLowerCase(); return s; }

static String urlDecode(const String &s){
  String out; out.reserve(s.length());
  for (size_t i=0;i<s.length();i++){
    char c=s[i];
    if (c=='+') out+=' ';
    else if (c=='%' && i+2<s.length()){ out += char((hexNib(s[i+1])<<4)|hexNib(s[i+2])); i+=2; }
    else out+=c;
  }
  return out;
}

static void writeAll(EthernetClient &c, const uint8_t* data, size_t len){
  size_t off=0;
  while(off<len){
    size_t chunk = len-off; if (chunk>1024) chunk=1024;
#if defined(ARDUINO_ARCH_SAMD)
    while (c.availableForWrite() < (int)chunk) { delay(1); }
#endif
    c.write(data+off, chunk);
    off += chunk;
  }
}

static void sendText(EthernetClient &c, const char* contentType, const String &body, int code=200){
  c.print(F("HTTP/1.1 ")); c.print(code); c.println(code==200 ? " OK" : "");
  c.print(F("Content-Type: ")); c.println(contentType);
  c.println(F("Connection: close"));
  c.println(F("Cache-Control: no-store"));
  c.print  (F("Content-Length: ")); c.println((unsigned long)body.length());
  c.println();
  writeAll(c, (const uint8_t*)body.c_str(), body.length());
}

static String queryField(const String& path, const String& key){
  int q = path.indexOf('?'); if (q < 0) return "";
  String qs = path.substring(q+1);
  String k = key + "=";
  int p = qs.indexOf(k); if (p < 0) return "";
  int e = qs.indexOf('&', p); if (e < 0) e = qs.length();
  return urlDecode(qs.substring(p + k.length(), e));
}

// Parse request line + headers (+ optional POST body)
static bool parseRequest(EthernetClient &c, String &method, String &path, int &contentLen, String &body){
  method=""; path=""; body=""; contentLen=0; c.setTimeout(3000);
  String headers;
  while (c.connected()){
    int ch = c.read(); if (ch<0){ delay(1); continue; }
    headers += char(ch);
    if (headers.endsWith("\r\n\r\n")) break;
    if ((int)headers.length() > 4096) break;
  }
  if (!headers.length()) return false;

  int lineEnd = headers.indexOf("\r\n"); if (lineEnd <= 0) return false;
  String reqLine = headers.substring(0, lineEnd);
  int sp1 = reqLine.indexOf(' ');
  int sp2 = reqLine.indexOf(' ', sp1+1);
  if (sp1<0) return false;
  method = reqLine.substring(0, sp1);
  path   = (sp2<0) ? reqLine.substring(sp1+1) : reqLine.substring(sp1+1, sp2);

#if WEB_DEBUG
  Serial.print("[WEB] "); Serial.print(method); Serial.print(' '); Serial.println(path);
#endif

  String lh = toLowerCopy(headers);
  int cl = lh.indexOf("\ncontent-length:");
  if (cl >= 0){
    int nl = lh.indexOf('\n', cl+1);
    String val = headers.substring(cl + 17, nl < 0 ? headers.length() : nl);
    val.trim(); contentLen = val.toInt();
  }
  if (method=="POST" && contentLen > 0){
    String b; b.reserve(contentLen);
    while ((int)b.length() < contentLen){
      int ch = c.read(); if (ch<0){ delay(1); continue; } b += char(ch);
    }
    body=b;
  }
  return true;
}

// ================== endpoints ==================
static String html();

static void handle_root(EthernetClient &c){ sendText(c, "text/html", html()); }

static void handle_logo(EthernetClient &c){
#if WEB_DEBUG
  Serial.println("[LOGO] Serving logo image");
#endif
  c.print(F("HTTP/1.1 200 OK\r\n"));
  c.print(F("Content-Type: image/png\r\n"));
  c.print(F("Content-Length: ")); c.println(logo_data_size);
  c.print(F("Cache-Control: no-cache\r\n"));
  c.println(F("Connection: close\r\n"));
  
  // Copy PROGMEM data to RAM and send it
  uint8_t buffer[1024];
  size_t remaining = logo_data_size;
  size_t offset = 0;
  
  while (remaining > 0) {
    size_t chunk_size = min(remaining, (size_t)1024);
    
    // Copy chunk from PROGMEM to RAM
    for (size_t i = 0; i < chunk_size; i++) {
      buffer[i] = pgm_read_byte(&logo_data[offset + i]);
    }
    
    // Send chunk
    c.write(buffer, chunk_size);
    
    offset += chunk_size;
    remaining -= chunk_size;
  }
#if WEB_DEBUG
  Serial.println("[LOGO] Logo sent successfully");
#endif
}

static void handle_status(EthernetClient &c){
  float busV=0, shuntV=0, currentA=0, powerW=0;
  sensors_read(busV, shuntV, currentA, powerW);

#if WEB_DEBUG
  Serial.print("[STATUS] Sensor values: busV="); Serial.print(busV, 6);
  Serial.print(", shuntV="); Serial.print(shuntV, 9);
  Serial.print(", currentA="); Serial.print(currentA, 6);
  Serial.print(", powerW="); Serial.print(powerW, 6);
  Serial.println();
#endif

  const uint16_t pwm8 = pwm_value(); // 0..65535
  const uint16_t pct  = (uint16_t)(((float)pwm8 * 100.0f) / 65535.0f + 0.5f);

  String j="{";
  j += "\"mac\":\""+config_get_mac_string()+"\",";
  j += "\"mqttClientId\":\""+config_get_mqtt_client_id()+"\",";
  j += "\"ip\":\""+utils::ip_to_str(Ethernet.localIP())+"\",";
  j += "\"dhcp\":" + String(cfg.dhcp ? "true" : "false") + ",";
  j += "\"mqtt\":\"" + String(strlen(cfg.mqttBroker) ? "configured" : "disabled") + "\",";
  j += "\"pwm\":" + String(pwm8) + ",";
  j += "\"pwmPct\":" + String(pct) + ",";
  j += "\"pwmMax\":" + String(65535) + ",";
  j += "\"pwmFreq\":" + String(pwm_frequency()) + ",";
  j += "\"busV\":" + String(busV,6) + ",";
  j += "\"shuntV\":" + String(shuntV,9) + ",";
  j += "\"currentA\":" + String(currentA,6) + ",";
  j += "\"powerW\":" + String(powerW,6) + ",";
  j += "\"rawPowerTopic\":\"" + String(cfg.mqttBaseTopic) + "/power" + "\",";
  j += "\"busVTopic\":\"" + String(cfg.mqttBaseTopic) + "/busV" + "\",";
  j += "\"shuntVTopic\":\"" + String(cfg.mqttBaseTopic) + "/shuntV" + "\",";
  j += "\"currentATopic\":\"" + String(cfg.mqttBaseTopic) + "/currentA" + "\",";
  j += "\"uptime\":" + String(millis()/1000) + ",";
  j += "\"cfg\":{";
  j += "\"dhcp\":" + String(cfg.dhcp ? "true" : "false") + ",";
  j += "\"ip\":\"" + utils::ip_to_str(utils::make_ip(cfg.ip)) + "\",";
  j += "\"gateway\":\"" + utils::ip_to_str(utils::make_ip(cfg.gateway)) + "\",";
  j += "\"subnet\":\"" + utils::ip_to_str(utils::make_ip(cfg.subnet)) + "\",";
  j += "\"mqttBroker\":\"" + String(cfg.mqttBroker) + "\",";
  j += "\"mqttPort\":" + String(cfg.mqttPort) + ",";
  j += "\"mqttTopic\":\"" + String(cfg.mqttBaseTopic) + "\"";
  j += "}}";
  sendText(c, "application/json", j);
}

static void apply_pwm_publish(uint16_t v){
#if WEB_DEBUG
  Serial.print("[PWM] apply request "); Serial.println(v);
#endif
  pwm_apply(v);        // pwm_apply handles 0..255 (and scales legacy 0..1023)
  mqtt_publish_now();
}

// Accept 0–255 (value) OR 0–100% (percent/pct/p)
static void handle_pwm(EthernetClient &c, const String& path, const String& body){
  int v = -1;
  bool usedPercent = false;
  bool setFrequency = false;

  // Check for frequency setting
  if (path.indexOf('?')>=0){
    String freqStr = queryField(path, "frequency");
    if (freqStr.length()){
      uint32_t freq = freqStr.toInt();
      if (freq >= 1 && freq <= 50000) {
        cfg.pwmFrequency = freq;
        pwm_set_frequency(freq);
        config_save();
        setFrequency = true;
        Serial.print("[WEB] Frequency set to ");
        Serial.print(freq);
        Serial.println(" Hz and saved to config");
      }
    }
  }

  // Try percent first
  if (path.indexOf('?')>=0){
    String sp = queryField(path, "percent");  // 0..100
    if (!sp.length()) sp = queryField(path, "pct");
    if (!sp.length()) sp = queryField(path, "p");
    if (sp.length()){
      int pct = sp.toInt();
      if (pct < 0) pct = 0;
      if (pct > 100) pct = 100;
      v = (int)((long)pct * 65535L + 50L) / 100L; // round to 16-bit
      usedPercent = true;
    }
  }

  // Fall back to raw 0..65535 value (16-bit)
  if (v < 0 && path.indexOf('?')>=0){
    String sv = queryField(path, "value");
    if (sv.length()) v = sv.toInt();
    if (v<0 || sv.length()==0){ sv = queryField(path, "v"); if (sv.length()) v = sv.toInt(); }
    if (v<0 || sv.length()==0){ sv = queryField(path, "pwm"); if (sv.length()) v = sv.toInt(); }
    if (v > 65535) v = 65535; // Clamp to 16-bit max
  }

#if WEB_DEBUG
  Serial.print("[PWM] path: "); Serial.print(path);
  Serial.print("  parsed="); Serial.print(v);
  Serial.print(usedPercent ? " (from %)" : " (raw)");
  Serial.println();
#endif

    // If only frequency was set, don't require PWM value
    if (v<0 && !setFrequency){ sendText(c, "text/plain", F("Bad PWM"), 400); return; }

    if (v >= 0) {
      apply_pwm_publish((uint16_t)v);
    }

  const bool wantReturn = (path.indexOf("return=1") >= 0);
  if (wantReturn){
    String html = F("<!doctype html><html><head><meta charset='utf-8'><title>PWM applied</title>"
                    "<meta http-equiv='refresh' content='0.3;url=/'></head>"
                    "<body style='font-family:system-ui,Arial,sans-serif'>"
                    "<p>PWM applied. Returning…</p>"
                    "<script>setTimeout(function(){location.href='/'},300);</script>"
                    "</body></html>");
    sendText(c, "text/html", html);
  } else {
    sendText(c, "text/plain", F("OK"));
  }
}

// ================== HTML ==================
static String html(){
  const String dhcpChecked = cfg.dhcp ? " checked" : "";
  const String ipStr  = utils::ip_to_str(utils::make_ip(cfg.ip));
  const String gwStr  = utils::ip_to_str(utils::make_ip(cfg.gateway));
  const String snStr  = utils::ip_to_str(utils::make_ip(cfg.subnet));
  const String broker = String(cfg.mqttBroker);
  const String topic  = String(cfg.mqttBaseTopic);
  const String port   = String(cfg.mqttPort ? cfg.mqttPort : 1883);
  const uint16_t pwm8 = pwm_value(); // 0..65535
  const uint16_t pct  = (uint16_t)(((float)pwm8 * 100.0f) / 65535.0f + 0.5f);
  const String ipDis  = cfg.dhcp ? " disabled" : "";

  String s =
R"HTML(<!doctype html><html><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>PWM-modulator - )HTML" + String(FW_TAG) + R"HTML(</title>
<style>
body{font-family:system-ui,Segoe UI,Roboto,Arial,sans-serif;max-width:900px;margin:24px auto;padding:0 12px}
fieldset{border:1px solid #ccc;border-radius:8px;margin:12px 0;padding:12px}
label{display:block;margin:8px 0 4px}
.row{display:grid;grid-template-columns:1fr 1fr 1fr;gap:12px}
input[type=text],input[type=number]{width:95%;padding:8px;border:1px solid #bbb;border-radius:6px}
.btn{display:inline-block;margin-top:12px;padding:10px 14px;border-radius:8px;border:0;background:#0a7;color:#fff;cursor:pointer;text-decoration:none}
.btn.secondary{background:#888}
.status{padding:10px;background:#f6f6f6;border-radius:8px;margin:12px 0;white-space:pre-wrap}
code{background:#eee;padding:2px 6px;border-radius:6px}
.input-inline{display:flex;gap:12px;align-items:center;max-width:520px;flex-wrap:wrap}
.input-inline form{display:flex;gap:10px;align-items:center}
.input-inline input{width:120px}
small.mono{font-family:ui-monospace,Consolas,Monaco,monospace}
</style></head><body>
<div style="display: flex; align-items: center; gap: 16px; margin-bottom: 24px;">
  <h1 style="margin: 0; color: #333;">PWM-modulator</h1>
  <img src="/logo.png" alt="Digital Waveform Logo" style="height: 24px; width: auto;">
</div>

<form id="cfgForm" method="GET" action="/save">
<fieldset>
<legend><b>Network</b></legend>
<label><input type="checkbox" id="dhcp" name="dhcp" value="1")HTML" + dhcpChecked + R"HTML(> Use DHCP</label>
<div class="row">
  <div><label>Static IP</label><input id="ip" name="ip" type="text" value=")HTML" + ipStr + R"HTML(" placeholder="192.168.1.222")HTML" + ipDis + R"HTML(></div>
  <div><label>Gateway</label><input id="gw" name="gateway" type="text" value=")HTML" + gwStr + R"HTML(" placeholder="192.168.1.1")HTML" + ipDis + R"HTML(></div>
  <div><label>Subnet</label><input id="sn" name="subnet" type="text" value=")HTML" + snStr + R"HTML(" placeholder="255.255.255.0")HTML" + ipDis + R"HTML(></div>
</div>
</fieldset>

<fieldset>
<legend><b>MQTT</b></legend>
<div class="row">
  <div><label>Broker</label><input id="broker" name="broker" type="text" value=")HTML" + broker + R"HTML("></div>
  <div><label>Port</label><input id="port" name="port" type="number" min="1" max="65535" value=")HTML" + port + R"HTML("></div>
  <div><label>Base Topic</label><input id="topic" name="topic" type="text" value=")HTML" + topic + R"HTML("></div>
</div>
<p style="margin:0.5em 0 0.2em 0"><small>MQTT Sensor Topics:</small></p>
<p style="margin:0.2em 0"><small><code id="rawt">)HTML" + topic + R"HTML(/power</code> | <code id="busVt">)HTML" + topic + R"HTML(/busV</code> | <code id="shuntVt">)HTML" + topic + R"HTML(/shuntV</code> | <code id="currentAt">)HTML" + topic + R"HTML(/currentA</code></small></p>
<p style="margin:0.2em 0"><small>MQTT PWM Topics:</small></p>
<p style="margin:0.2em 0"><small><code id="rawt">)HTML" + topic + R"HTML(/pwm</code> | <code id="busVt">)HTML" + topic + R"HTML(/percent</code> | <code id="shuntVt">)HTML" + topic + R"HTML(/frequency</code></small></p>
</fieldset>
</form>

<fieldset>
<legend><b>MQTT Commands</b></legend>
<p><small>Send PWM commands via MQTT:</small></p>
<div class="row">
  <div><label>Set PWM (0-65535)</label><code id="setPwmTopic">)HTML" + topic + R"HTML(/set/pwm</code></div>
  <div><label>Set Percent (0-100%)</label><code id="setPctTopic">)HTML" + topic + R"HTML(/set/percent</code></div>
  <div><label>Set Frequency (1-50000 Hz)</label><code id="setFreqTopic">)HTML" + topic + R"HTML(/set/frequency</code></div>
</div>
<p style="margin:0.2em 0"><small class="mono">Examples: </small></p>
<p style="margin:0.2em 0"><small class="mono">Publish "6554" to <span id="setPwmExample">)HTML" + topic + R"HTML(/set/pwm</span>, "10" to <span id="setPctExample">)HTML" + topic + R"HTML(/set/percent</span>, or "5000" to <span id="setFreqExample">)HTML" + topic + R"HTML(/set/frequency</span></small></p>
</fieldset>

<fieldset>
<legend><b>PWM Control</b></legend>
<div class="input-inline">
  <!-- Raw 0..65535 -->
  <form method="GET" action="/pwm">
    <label for="pwmInput">PWM (0–65535)</label>
    <input name="value" id="pwmInput" type="number" min="0" max="65535" step="1" value=")HTML" + String(pwm8) + R"HTML(">
    <input type="hidden" name="return" value="1">
    <button class="btn" type="submit">Apply</button>
  </form>

  <!-- Percent 0..100 -->
  <form method="GET" action="/pwm">
    <label for="pctInput">Percent (0–100%)</label>
    <input name="percent" id="pctInput" type="number" min="0" max="100" step="1" value=")HTML" + String(pct) + R"HTML(">
    <input type="hidden" name="return" value="1">
    <button class="btn" type="submit">Apply %</button>
  </form>
</div>

<!-- PWM Frequency Control -->
<div class="input-inline">
  <form method="GET" action="/pwm">
    <label for="freqInput">Frequency (Hz)</label>
    <input name="frequency" id="freqInput" type="number" min="1" max="50000" step="1" value=")HTML" + String(cfg.pwmFrequency) + R"HTML(">
    <input type="hidden" name="return" value="1">
    <button class="btn" type="submit">Set Freq</button>
  </form>
</div>

<!-- Frequency Presets -->
<div class="input-inline">
  <form method="GET" action="/pwm">
    <label>Presets</label>
    <input type="hidden" name="frequency" value="100">
    <input type="hidden" name="return" value="1">
    <button class="btn" type="submit">100Hz</button>
  </form>
  <form method="GET" action="/pwm">
    <input type="hidden" name="frequency" value="1000">
    <input type="hidden" name="return" value="1">
    <button class="btn" type="submit">1kHz</button>
  </form>
  <form method="GET" action="/pwm">
    <input type="hidden" name="frequency" value="10000">
    <input type="hidden" name="return" value="1">
    <button class="btn" type="submit">10kHz</button>
  </form>
  <form method="GET" action="/pwm">
    <input type="hidden" name="frequency" value="20000">
    <input type="hidden" name="return" value="1">
    <button class="btn" type="submit">20kHz</button>
  </form>
  <form method="GET" action="/pwm">
    <input type="hidden" name="frequency" value="50000">
    <input type="hidden" name="return" value="1">
    <button class="btn" type="submit">50kHz</button>
  </form>
</div>

<p><small class="mono">Current: <span id="pwmNow">)HTML" + String(pwm8) + R"HTML(</span> / 65535 (~<span id="pwmPct">)HTML" + String(pct) + R"HTML(</span>%) at <span id="pwmFreq">)HTML" + String(cfg.pwmFrequency) + R"HTML(</span> Hz</small></p>
</fieldset>

<fieldset>
<legend><b>INA226 Sensor Readings</b></legend>
<div class="row">
  <div><label>Bus Voltage</label><div class="status" style="margin:0;padding:8px;text-align:center;font-size:18px;font-weight:bold" id="busVDisplay">Loading...</div></div>
  <div><label>Current</label><div class="status" style="margin:0;padding:8px;text-align:center;font-size:18px;font-weight:bold" id="currentDisplay">Loading...</div></div>
  <div><label>Power</label><div class="status" style="margin:0;padding:8px;text-align:center;font-size:18px;font-weight:bold" id="powerDisplay">Loading...</div></div>
</div>
<p><small class="mono">Shunt Voltage: <span id="shuntVDisplay">Loading...</span></small></p>
<p><small><em>Note: INA226 power meter readings may become less accurate at PWM frequencies above 1kHz due to switching noise interference.</em></small></p>
</fieldset>

<div class="status" id="status">Loading status...</div>

<button class="btn" id="saveBtn" type="submit" form="cfgForm">Save & Reboot</button>
<button class="btn secondary" id="refreshBtn" type="button">Refresh Status</button>

<script>
console.log('JavaScript starting...');
let dhcp=document.getElementById('dhcp');
let ip=document.getElementById('ip'), gw=document.getElementById('gw'), sn=document.getElementById('sn');
let broker=document.getElementById('broker'), port=document.getElementById('port'), topic=document.getElementById('topic');
let statusBox=document.getElementById('status'), rawt=document.getElementById('rawt');
let busVt=document.getElementById('busVt'), shuntVt=document.getElementById('shuntVt'), currentAt=document.getElementById('currentAt');
let setPwmTopic=document.getElementById('setPwmTopic'), setPctTopic=document.getElementById('setPctTopic'), setFreqTopic=document.getElementById('setFreqTopic');
let setPwmExample=document.getElementById('setPwmExample'), setPctExample=document.getElementById('setPctExample'), setFreqExample=document.getElementById('setFreqExample');

function toggleStaticInputs(){ const dis=dhcp.checked; ip.disabled=dis; gw.disabled=dis; sn.disabled=dis; }
function updateRaw(){ 
  let base = topic.value.replace(/\/+$/,'');
  rawt.textContent = base + "/power";
  busVt.textContent = base + "/busV";
  shuntVt.textContent = base + "/shuntV";
  currentAt.textContent = base + "/currentA";
  setPwmTopic.textContent = base + "/set/pwm";
  setPctTopic.textContent = base + "/set/percent";
  setFreqTopic.textContent = base + "/set/frequency";
  setPwmExample.textContent = base + "/set/pwm";
  setPctExample.textContent = base + "/set/percent";
  setFreqExample.textContent = base + "/set/frequency";
}

async function loadStatus(){
  console.log('loadStatus function called');
  try{
    console.log('Fetching /status...');
    let r=await fetch('/status',{cache:'no-store'}); 
    console.log('Response received:', r.status);
    let j=await r.json();
    console.log('JSON parsed successfully');
    console.log('Full JSON response:', JSON.stringify(j, null, 2));
    let baseTopic = (j.cfg && j.cfg.mqttTopic) || "metro-m4";
    statusBox.textContent = "MAC: " + j.mac + "\\n" +
      "MQTT Client ID: " + j.mqttClientId + "\\n" +
      "IP: " + j.ip + " (DHCP: " + j.dhcp + ")\\n" +
      "MQTT: " + j.mqtt + "\\n" +
      "PWM: " + j.pwm + "/" + j.pwmMax + " (" + j.pwmPct + "%) at " + j.pwmFreq + " Hz\\n" +
      "\\n=== INA226 Sensor Readings ===" +
      "\\nBus Voltage: " + j.busV.toFixed(3) + " V" + (j.busV < 10.0 && j.busV > 0.1 ? " [LOW VOLTAGE PROTECTION]" : "") +
      "\\nShunt Voltage: " + j.shuntV.toFixed(6) + " V" +
      "\\nCurrent: " + j.currentA.toFixed(3) + " A" +
      "\\nPower: " + j.powerW.toFixed(3) + " W" +
      "\\n\\n=== MQTT Topics ===" +
      "\\n" + baseTopic + "/busV -> " + j.busV.toFixed(3) + " V" +
      "\\n" + baseTopic + "/shuntV -> " + j.shuntV.toFixed(6) + " V" +
      "\\n" + baseTopic + "/currentA -> " + j.currentA.toFixed(3) + " A" +
      "\\n" + baseTopic + "/power -> " + Math.round(j.powerW) + " W" +
      "\\n" + baseTopic + "/pwm -> " + j.pwm +
      "\\n\\nUptime: " + j.uptime + " s";
    // Only update input fields if they haven't been modified by user
    if (!document.getElementById('pwmInput').hasAttribute('data-user-modified')) {
      document.getElementById('pwmInput').value=j.pwm;
    }
    if (!document.getElementById('pctInput').hasAttribute('data-user-modified')) {
      document.getElementById('pctInput').value=j.pwmPct;
    }
    if (!document.getElementById('freqInput').hasAttribute('data-user-modified')) {
      document.getElementById('freqInput').value=j.pwmFreq;
    }
    document.getElementById('pwmNow').textContent=j.pwm;
    document.getElementById('pwmPct').textContent=j.pwmPct;
    document.getElementById('pwmFreq').textContent=j.pwmFreq;
    
    // Debug: Log the sensor values
    console.log('API Response sensor values: busV=' + j.busV + ', currentA=' + j.currentA + ', powerW=' + j.powerW + ', shuntV=' + j.shuntV);
    console.log('Sensor value types: busV=' + typeof j.busV + ', currentA=' + typeof j.currentA + ', powerW=' + typeof j.powerW + ', shuntV=' + typeof j.shuntV);
    
    // Simple direct update with validation
    try {
      // Always try to update, even if values are 0
      console.log('Attempting to update displays with values: busV=' + j.busV + ', currentA=' + j.currentA + ', powerW=' + j.powerW + ', shuntV=' + j.shuntV);
      
      // Check for voltage protection
      let voltageProtection = j.busV < 10.0 && j.busV > 0.1;
      let busVText = j.busV.toFixed(3) + " V";
      if (voltageProtection) {
        busVText += " [PROTECTED]";
      }
      
      document.getElementById('busVDisplay').innerHTML = busVText;
      document.getElementById('currentDisplay').innerHTML = j.currentA.toFixed(3) + " A";
      document.getElementById('powerDisplay').innerHTML = j.powerW.toFixed(1) + " W";
      document.getElementById('shuntVDisplay').innerHTML = j.shuntV.toFixed(6) + " V";
      
      console.log('Successfully updated displays');
    } catch (e) {
      console.error('Error updating sensor displays:', e);
      // Show error in displays
      document.getElementById('busVDisplay').innerHTML = "Error";
      document.getElementById('currentDisplay').innerHTML = "Error";
      document.getElementById('powerDisplay').innerHTML = "Error";
      document.getElementById('shuntVDisplay').innerHTML = "Error";
    }
    
  }catch(e){ 
    console.error('Status load error:', e);
    statusBox.textContent="Failed to load status: "+e; 
    // Show raw response for debugging
    console.log('Raw response that failed to parse:', await fetch('/status').then(r => r.text()));
  }
}

document.getElementById('refreshBtn').onclick=loadStatus;
dhcp.addEventListener('change', toggleStaticInputs);
topic.addEventListener('input', updateRaw);

// Add event listeners to prevent auto-refresh from overwriting user input
document.getElementById('pwmInput').addEventListener('input', function() {
  this.setAttribute('data-user-modified', 'true');
});
document.getElementById('pctInput').addEventListener('input', function() {
  this.setAttribute('data-user-modified', 'true');
});
document.getElementById('freqInput').addEventListener('input', function() {
  this.setAttribute('data-user-modified', 'true');
});

// Clear user-modified flag when forms are submitted
document.querySelectorAll('form').forEach(form => {
  form.addEventListener('submit', function() {
    document.getElementById('pwmInput').removeAttribute('data-user-modified');
    document.getElementById('pctInput').removeAttribute('data-user-modified');
    document.getElementById('freqInput').removeAttribute('data-user-modified');
  });
});

toggleStaticInputs(); updateRaw();

// Test if elements exist and can be updated
setTimeout(() => {
  console.log('Testing elements...');
  let busV = document.getElementById('busVDisplay');
  let current = document.getElementById('currentDisplay');
  let power = document.getElementById('powerDisplay');
  let shuntV = document.getElementById('shuntVDisplay');
  
  if (busV && current && power && shuntV) {
    console.log('All sensor display elements found');
    // Test if we can update them
    busV.innerHTML = "Loading...";
    current.innerHTML = "Loading...";
    power.innerHTML = "Loading...";
    shuntV.innerHTML = "Loading...";
    console.log('Test update completed');
  } else {
    console.error('Missing elements: busV=' + busV + ', current=' + current + ', power=' + power + ', shuntV=' + shuntV);
  }
}, 100);

// Auto-refresh sensor readings every 3 seconds
loadStatus(); // Load immediately
setInterval(loadStatus, 3000);
</script></body></html>)HTML";
  return s;
}

// ================== SAVE helper ==================
static void doSaveFromKV(bool dh, const String& ipS, const String& gwS, const String& snS,
                         const String& brokerS, uint16_t portV, const String& topicS,
                         EthernetClient &c){
  if (!dh){
    uint8_t ip[4],gw[4],sn[4];
    if (!utils::parse_ip(ipS, ip) || !utils::parse_ip(gwS, gw) || !utils::parse_ip(snS, sn)){
      sendText(c, "text/plain", F("Invalid IP/gateway/subnet"), 400);
      return;
    }
    memcpy(cfg.ip, ip, 4); memcpy(cfg.gateway, gw, 4); memcpy(cfg.subnet, sn, 4);
  }
  cfg.dhcp = dh;

  String topic = topicS; topic.trim(); if (topic.length()==0) topic="metro-m4";
  while (topic.endsWith("/")) topic.remove(topic.length()-1);
  String broker = brokerS; broker.trim();

  strlcpy(cfg.mqttBroker, broker.c_str(), sizeof(cfg.mqttBroker));
  cfg.mqttPort = portV ? portV : 1883;
  strlcpy(cfg.mqttBaseTopic, topic.c_str(), sizeof(cfg.mqttBaseTopic));

  config_save();

  String target = dh ? String("/") : (String("http://")+ipS+"/");
  String html = F("<!doctype html><html><head><meta charset='utf-8'><title>Saved - Rebooting</title>");
  html += F("<meta http-equiv='refresh' content='2;url="); html += target; html += F("'>");
  html += F("</head><body style='font-family:system-ui,Arial,sans-serif'><h2>Saved. Rebooting…</h2><p>Redirecting to <a href='");
  html += target; html += F("'>"); html += target; html += F("</a></p>");
  if (dh) html += F("<p><small>DHCP may give a new IP. If this page doesn't return, check serial/router.</small></p>");
  html += F("<script>const u='"); html += target; html += F("';function ping(){fetch(u+'status',{cache:'no-store'}).then(()=>location.href=u).catch(()=>setTimeout(ping,1000));}setTimeout(ping,2000);</script>");
  html += F("</body></html>");
  sendText(c, "text/html", html);
  delay(600);
  NVIC_SystemReset();
}

// ================== server loop ==================
void web_init(){ server.begin(); }

void web_handle(){
  EthernetClient client = server.available();
  if (!client) return;

  String method, path, body; int contentLen=0;
  if (!parseRequest(client, method, path, contentLen, body)) { client.stop(); return; }

  if (method=="GET" && path=="/")                   { handle_root(client); }
  else if (method=="GET" && path=="/status")        { handle_status(client); }
  else if (method=="GET" && path=="/logo.png")      { handle_logo(client); }
  else if (method=="GET" && path=="/favicon.ico")   { handle_logo(client); }  // Use logo as favicon
  else if (path.startsWith("/pwm"))                 { handle_pwm(client, path, (method=="POST")?body:String()); }
  else if (method=="GET" && path.startsWith("/save?")){
    auto q=[&](const char* k){ return queryField(path, String(k)); };
    doSaveFromKV(q("dhcp")=="1", q("ip"), q("gateway"), q("subnet"),
                 q("broker"), (uint16_t)q("port").toInt(), q("topic"), client);
  }
  else if (method=="POST" && path=="/save"){
    auto getF=[&](const String& k){ String K=k+"="; int p=body.indexOf(K); if(p<0) return String(""); int e=body.indexOf('&',p); if(e<0) e=body.length(); return urlDecode(body.substring(p+K.length(),e)); };
    bool dh = getF("dhcp")=="1";
    doSaveFromKV(dh, getF("ip"), getF("gateway"), getF("subnet"),
                      getF("broker"), (uint16_t)getF("port").toInt(), getF("topic"), client);
  }
  else { sendText(client, "text/plain", F("Not found"), 404); }

  delay(2);
  client.stop();
}
