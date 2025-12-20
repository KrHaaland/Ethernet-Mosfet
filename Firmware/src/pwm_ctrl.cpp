#include "pwm_ctrl.h"
#include "config_store.h"
#include <sam.h>

static uint16_t g_pwm = 0; // Now supports 0-65535 (16-bit)
static uint32_t g_frequency = 1000; // Default 1kHz
static bool tcc0_configured = false;

// Helper functions for TCC0 PWM
struct Cfg { uint32_t prescReg; uint32_t per; };
static Cfg chooseCfg(uint32_t clkHz, float wantHz) {
  const struct { uint32_t reg, div; } P[] = {
    { TCC_CTRLA_PRESCALER_DIV1,1 },{ TCC_CTRLA_PRESCALER_DIV2,2 },
    { TCC_CTRLA_PRESCALER_DIV4,4 },{ TCC_CTRLA_PRESCALER_DIV8,8 },
    { TCC_CTRLA_PRESCALER_DIV16,16 },{ TCC_CTRLA_PRESCALER_DIV64,64 },
    { TCC_CTRLA_PRESCALER_DIV256,256 },{ TCC_CTRLA_PRESCALER_DIV1024,1024 }
  };
  for (auto p : P) {
    double per1 = (double)clkHz / (p.div * (double)wantHz);
    if (per1 >= 1.0 && per1 <= 16777216.0) {
      uint32_t per = (uint32_t)(per1 - 1.0 + 0.5);
      return { p.reg, per };
    }
  }
  return { TCC_CTRLA_PRESCALER_DIV1024, 0xFFFFFF };
}

static inline void waitSync() { while (TCC0->SYNCBUSY.reg) {} }

// Force PA21 to peripheral G: TCC0/WO[1]
static void mux_PA21_to_TCC0_WO1_G() {
  const uint8_t pin = 21; // PA21
  // Enable peripheral mux on PA21
  PORT->Group[PORTA].PINCFG[pin].bit.PMUXEN = 1;
  // Odd pin -> PMUXO field; set to function G using device macro
  uint8_t idx = pin >> 1; // PMUX[10] (covers PA20/PA21)
  PORT->Group[PORTA].PMUX[idx].reg =
      (PORT->Group[PORTA].PMUX[idx].reg & ~PORT_PMUX_PMUXO_Msk) |
       PORT_PMUX_PMUXO(MUX_PA21G_TCC0_WO1);
}

// Start PWM on D8/PA21 using TCC0 WO[1]
static void startPWM_D8_TCC0(uint32_t freqHz, float dutyPct) {
  mux_PA21_to_TCC0_WO1_G();              // route pin first

  // Turn on TCC0 bus clock
  MCLK->APBBMASK.reg |= MCLK_APBBMASK_TCC0;

  // Route GCLK0 (120 MHz on Metro M4) to TCC0
  GCLK->PCHCTRL[TCC0_GCLK_ID].bit.CHEN = 0;
  GCLK->PCHCTRL[TCC0_GCLK_ID].reg = GCLK_PCHCTRL_GEN_GCLK0 | GCLK_PCHCTRL_CHEN;

  // Reset / configure TCC0
  TCC0->CTRLA.bit.ENABLE = 0; waitSync();
  TCC0->CTRLA.bit.SWRST  = 1; waitSync();

  const uint32_t CLK = F_CPU; // e.g. 120 MHz
  Cfg c = chooseCfg(CLK, freqHz);

  TCC0->CTRLA.reg |= c.prescReg;
  TCC0->WAVE.reg   = TCC_WAVE_WAVEGEN_NPWM; waitSync();

  TCC0->PER.reg = c.per; waitSync();

  // Duty (WO[1] -> CC[1])
  if (dutyPct < 0) dutyPct = 0;
  if (dutyPct > 100) dutyPct = 100;
  uint32_t cc = (uint32_t)((c.per + 1) * (dutyPct / 100.0f));
  if (cc > c.per) cc = c.per;
  TCC0->CC[1].reg = cc; while (TCC0->SYNCBUSY.bit.CC1);

  TCC0->WEXCTRL.bit.OTMX = 0; // default mapping WO[x]→CC[x]
  TCC0->CTRLA.bit.ENABLE = 1; waitSync();
  
  tcc0_configured = true;
}

void pwm_init() {
  // Set frequency from config, with safety check
  g_frequency = cfg.pwmFrequency;
  
  // Safety check: if frequency is 0, set to default 1000 Hz
  if (g_frequency == 0) {
    Serial.println("[PWM] Warning: Frequency was 0, setting to default 1000 Hz");
    g_frequency = 1000;
    cfg.pwmFrequency = 1000;
    config_save(); // Save the corrected frequency
  }
  
  Serial.print("[PWM] Initializing PWM on pin ");
  Serial.print(MOSFET_PWM_PIN);
  Serial.print(" at ");
  Serial.print(g_frequency);
  Serial.println(" Hz");
  
  // Debug: Show config values
  Serial.print("[PWM] Config PWM Default: ");
  Serial.print(cfg.pwmDefault);
  Serial.print(", Config PWM Frequency: ");
  Serial.println(cfg.pwmFrequency);
  
  // Set up basic pin mode as fallback
  analogWriteResolution(8);
  pinMode(MOSFET_PWM_PIN, OUTPUT);
  
  // Initialize TCC0 PWM
  Serial.println("[PWM] 🔧 Configuring TCC0 WO[1] for PA21 (pin 8) using function G");
  startPWM_D8_TCC0(g_frequency, 0.0f); // Start with 0% duty cycle
  
  // Set initial PWM value from config
  pwm_apply(cfg.pwmDefault);
}

void pwm_apply(uint16_t v) {
  // Accept 0..65535 for 16-bit resolution
  uint32_t val = v;
  if (val > 65535) val = 65535;

  g_pwm = (uint16_t)val;
  
  if (tcc0_configured) {
    // Use TCC0 WO[1] (CC[1]) with 16-bit resolution
    float dutyPct = (val * 100.0f) / 65535.0f;
    uint32_t per = TCC0->PER.reg;
    if (dutyPct < 0) dutyPct = 0;
    if (dutyPct > 100) dutyPct = 100;
    uint32_t cc = (uint32_t)((per + 1) * (dutyPct / 100.0f));
    if (cc > per) cc = per;
    TCC0->CC[1].reg = cc; while (TCC0->SYNCBUSY.bit.CC1);
    
    Serial.print("[PWM] TCC0 WO[1]: ");
    Serial.print(val);
    Serial.print("/65535 (");
    Serial.print(dutyPct, 2);
    Serial.print("%) at ");
    Serial.print(g_frequency);
    Serial.println(" Hz");
  } else {
    // Fallback to analogWrite (8-bit only)
    uint8_t analogVal = (val * 255UL) / 65535UL;
    analogWrite(MOSFET_PWM_PIN, analogVal);
    Serial.print("[PWM] analogWrite: ");
    Serial.print(analogVal);
    Serial.print("/255 (from ");
    Serial.print(val);
    Serial.print("/65535) at ~1.83kHz [TCC0 not configured]");
    Serial.println();
  }
}

void pwm_set_frequency(uint32_t freq_hz) {
  // Clamp frequency to reasonable range (1Hz to 50kHz)
  if (freq_hz < 1) freq_hz = 1;
  if (freq_hz > 50000) freq_hz = 50000;
  
  g_frequency = freq_hz;
  
  if (tcc0_configured) {
    // Re-init preserving duty
    uint32_t per = TCC0->PER.reg, cc1 = TCC0->CC[1].reg;
    float duty = (per == 0) ? 0.0f : 100.0f * (float)cc1 / (float)(per + 1);
    startPWM_D8_TCC0(freq_hz, duty);
    
    Serial.print("[PWM] 🔧 Frequency changed to ");
    Serial.print(freq_hz);
    Serial.println(" Hz");
  } else {
    Serial.print("[PWM] 🔧 Frequency setting stored: ");
    Serial.print(freq_hz);
    Serial.println(" Hz (TCC0 not configured)");
  }
}

uint16_t pwm_value() { return g_pwm; }
uint32_t pwm_frequency() { return g_frequency; }
