#pragma once
#include <Arduino.h>

void sensors_init();
void sensors_read(float &busV, float &shuntV, float &currentA, float &powerW);
