#pragma once
#include <Arduino.h>
#include <IPAddress.h>

namespace utils {
  String  ip_to_str(const IPAddress &ip);
  bool    parse_ip(const String &s, uint8_t out[4]);
  IPAddress make_ip(const uint8_t a[4]);
}

uint32_t utils_crc32(const uint8_t* data, size_t len);
