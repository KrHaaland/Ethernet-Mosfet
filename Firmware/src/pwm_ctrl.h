#pragma once
#include <Arduino.h>

#ifndef MOSFET_PWM_PIN
#define MOSFET_PWM_PIN 8
#endif

void     pwm_init();
void     pwm_apply(uint16_t val);  // 0..1023
void     pwm_set_frequency(uint32_t freq_hz);
uint16_t pwm_value();
uint32_t pwm_frequency();
