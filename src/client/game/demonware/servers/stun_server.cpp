#include <std_include.hpp>

#include "stun_server.hpp"

#include "../byte_buffer.hpp"

#include <utils/cryptography.hpp>

namespace demonware {
namespace {
uint16_t external_port() {
  static const auto port = static_cast<uint16_t>(
      1024 + utils::cryptography::random::get_integer() % 64512);
  return port;
}
} // namespace

void stun_server::handle(const endpoint_data &endpoint,
                         const std::string &packet) {
  uint8_t type, version, padding;

  byte_buffer buffer(packet);
  buffer.set_use_data_types(false);
  buffer.read_ubyte(&type);
  buffer.read_ubyte(&version);
  buffer.read_ubyte(&padding);

  switch (type) {
  case 30:
    this->ip_discovery(endpoint);
    break;
  case 20:
    this->nat_discovery(endpoint);
    break;
  default:
    break;
  }
}

void stun_server::ip_discovery(const endpoint_data &endpoint) {
  const uint32_t ip = endpoint.address.sin_addr.s_addr;

  byte_buffer buffer;
  buffer.set_use_data_types(false);
  buffer.write_ubyte(31);               // type
  buffer.write_ubyte(2);                // version
  buffer.write_ubyte(0);                // version
  buffer.write_uint32(ip);              // external ip
  buffer.write_uint16(external_port()); // port

  this->send(endpoint, buffer.get_buffer());
}

void stun_server::nat_discovery(const endpoint_data &endpoint) {
  const uint32_t ip = endpoint.address.sin_addr.s_addr;

  byte_buffer buffer;
  buffer.set_use_data_types(false);
  buffer.write_ubyte(21);                   // type
  buffer.write_ubyte(2);                    // version
  buffer.write_ubyte(0);                    // version
  buffer.write_uint32(ip);                  // external ip
  buffer.write_uint16(external_port());     // port
  buffer.write_uint32(this->get_address()); // server ip
  buffer.write_uint16(3074);                // server port

  this->send(endpoint, buffer.get_buffer());
}
} // namespace demonware
