#include "indicator.h"
#include <Adafruit_NeoPixel.h>

static Adafruit_NeoPixel pix(NEOPIXEL_COUNT, NEOPIXEL_PIN, NEO_GRB + NEO_KHZ800);

static void setColor(uint8_t r,uint8_t g,uint8_t b) {
  pix.setPixelColor(0, pix.Color(r,g,b));
  pix.show();
}

void indicator_init() {
  pix.begin();
  pix.setBrightness(3);
}

void indicator_set_booting()   { setColor(255,255,  0); } // amber
void indicator_set_no_link()   { setColor(255,  0, 40); } // red
void indicator_set_mqtt_wait() { setColor(  0, 0,255); } // blue
void indicator_set_ok()        { setColor(  0,255, 0); } // green
