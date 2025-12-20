#include "net_mgr.h"
#include <Ethernet.h>
#include "config_store.h"
#include "utils.h"

static void eth_reset() {
#if (W5500_RST_PIN >= 0)
  pinMode(W5500_RST_PIN, OUTPUT);
  digitalWrite(W5500_RST_PIN, LOW); delay(10);
  digitalWrite(W5500_RST_PIN, HIGH); delay(50);
#endif
}

void net_begin() {
  Ethernet.init(W5500_CS_PIN);
  eth_reset();

  if (cfg.dhcp) {
    if (Ethernet.begin(cfg.mac) == 0) {
      IPAddress ip = utils::make_ip(cfg.ip);
      IPAddress gw = utils::make_ip(cfg.gateway);
      IPAddress sn = utils::make_ip(cfg.subnet);
      IPAddress dns = gw;
      Ethernet.begin(cfg.mac, ip, dns, gw, sn);
    }
  } else {
    IPAddress ip = utils::make_ip(cfg.ip);
    IPAddress gw = utils::make_ip(cfg.gateway);
    IPAddress sn = utils::make_ip(cfg.subnet);
    IPAddress dns = gw;
    Ethernet.begin(cfg.mac, ip, dns, gw, sn);
  }
  delay(100);
}

bool net_link_ok() {
  return Ethernet.hardwareStatus() != EthernetNoHardware && Ethernet.linkStatus() == LinkON;
}

String net_local_ip_str() {
  return utils::ip_to_str(Ethernet.localIP());
}
