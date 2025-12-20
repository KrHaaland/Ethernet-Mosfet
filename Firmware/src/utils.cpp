#include "utils.h"

String utils::ip_to_str(const IPAddress &ip) {
  return String(ip[0])+"."+String(ip[1])+"."+String(ip[2])+"."+String(ip[3]);
}

bool utils::parse_ip(const String &s, uint8_t out[4]) {
  int p[4]; char tail;
  if (sscanf(s.c_str(), "%d.%d.%d.%d%c", &p[0],&p[1],&p[2],&p[3], &tail) < 4) return false;
  for (int i=0;i<4;i++) { if (p[i]<0 || p[i]>255) return false; out[i]=(uint8_t)p[i]; }
  return true;
}

IPAddress utils::make_ip(const uint8_t a[4]) { return IPAddress(a[0],a[1],a[2],a[3]); }

// CRC32
static uint32_t upd(uint32_t crc, uint8_t b) {
  crc ^= b;
  for (uint8_t i=0;i<8;i++) crc = (crc & 1) ? (crc>>1) ^ 0xEDB88320UL : (crc>>1);
  return crc;
}
uint32_t utils_crc32(const uint8_t* data, size_t len) {
  uint32_t crc = 0xFFFFFFFFUL;
  for (size_t i=0;i<len;i++) crc = upd(crc, data[i]);
  return ~crc;
}
