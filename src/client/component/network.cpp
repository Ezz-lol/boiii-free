#include <std_include.hpp>

#include <game/fragment_handler.hpp>

#include <game/utils.hpp>
#include <loader/component_loader.hpp>

#include "command.hpp"
#include "network.hpp"
#include "scheduler.hpp"

#include <str.hpp>

#include <utils/hook.hpp>
#include <utils/string.hpp>

#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>

namespace network {
namespace {
std::atomic<uint16_t> bound_port{};
utils::hook::detour handle_packet_internal_hook{};
utils::hook::detour net_adr_to_string_hook{};

static std::unordered_map<std::string, callback> callbacks{};

int64_t handle_command(const game::net::netadr_t *address, const char *command,
                       const game::net::msg::msg_t *message,
                       game::LocalClientNum_t localClientNum) {

#ifndef NDEBUG
  game::trace(
      "[Network] handle_command called with address: \"{}\", command: \"{}\", "
      "localClientNum: {}",
      address == nullptr ? "NULL" : address->serialize(),
      command == nullptr ? "NULL" : command, serialize(localClientNum));
#endif

  const std::string cmd_string = utils::string::to_lower(command);
  const size_t offset = cmd_string.size() + 5;

  std::basic_string_view<uint8_t> data;
  if (message->cursize > 0 &&
      std::cmp_greater_equal(message->cursize, offset)) {
    data = std::basic_string_view(message->data + offset,
                                  message->cursize - offset);
  }

  if (callbacks.contains(cmd_string)) {
    try {
      callbacks[cmd_string](*address, data, localClientNum);
    } catch (const std::exception &e) {
      game::println(game::PrintOutput::STDERR,
                    "[Network] handle_command error: {}", e.what());
#ifndef NDEBUG
      game::trace("[Network] handle_command error: {}", e.what());
#endif

    } catch (...) {
    }

    return static_cast<int64_t>(false);
  }

  return static_cast<int64_t>(true);
}

bool cl_dispatch_connectionless_packet_stub(
    game::LocalClientNum_t local_client_num, game::net::netadr_t from,

    game::net::msg::msg_t *msg, [[maybe_unused]] int32_t time) {
  const command::params params;
  const char *c = params.get(0);

  return static_cast<bool>(handle_command(&from, c, msg, local_client_num));
}

void handle_command_stub(utils::hook::assembler &a) {
  a.pushad64();

  a.get().mov(rdx, rcx);  // command
  a.get().mov(r8, r12);   // msg
  a.get().mov(rcx, r15);  // address
  a.get().mov(r9d, r14d); // localClientNum

  a.call_aligned(handle_command);

  a.get().mov(qword_ptr(rsp, 0x78), rax);

  a.popad64();

  a.get().ret();
}

bool socket_set_blocking(const SOCKET sock, const bool blocking) {
  unsigned long mode = blocking ? 0 : 1;
  return ioctlsocket(sock, FIONBIO, &mode) == 0;
}

uint16_t first_free_port(const uint16_t base_port) {
  WSADATA wsa_data{};
  WSAStartup(MAKEWORD(2, 2), &wsa_data);
  const auto _ = gsl_lite::finally([] { WSACleanup(); });
  for (uint16_t port = base_port; port < base_port + 10; ++port) {
    const SOCKET sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons(port);
    const bool free = bind(sock, reinterpret_cast<sockaddr *>(&addr),
                           sizeof(addr)) != SOCKET_ERROR;
    closesocket(sock);
    if (free) {
      return port;
    }
  }
  return base_port;
}

uint16_t first_free_client_port() { return first_free_port(27017); }

void print_port_in_use_warning(const uint16_t wanted_port,
                               const uint16_t port) {
  game::println("[WARNING] Port {} is already in use, so the server is running "
                "on port {} instead. Players, port forwarding and admin tools "
                "set to port {} won't reach it.",
                static_cast<uint32_t>(wanted_port), static_cast<uint32_t>(port),
                static_cast<uint32_t>(wanted_port));
}

// Demonware takes the server's own address from net_port when it starts,
// before our socket is bound. If the port is taken, our socket falls back to
// the next one, but players would still be given net_port for the server's
// lobby, which on the same PC is the game's own port. So move net_port first
int32_t dw_server_port_stub([[maybe_unused]] game::EngineDependentDvar dvar) {
  if (bound_port) {
    return bound_port;
  }
  const uint16_t port = first_free_port(game::port());
  if (port != game::port()) {
    print_port_in_use_warning(game::port(), port);
    auto *net_port = game::net_port->sv->resolve();
    (void)net_port->current().set(static_cast<int32_t>(port));
    (void)net_port->latched().set(static_cast<int32_t>(port));
  }
  return port;
}

void create_ip_socket() {
  SOCKET &sock = *game::net::ip_socket;
  if (static_cast<uintptr_t>(sock) == 0) {
    sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (sock == static_cast<uintptr_t>(INVALID_SOCKET)) {
      throw std::runtime_error("Unable to create socket");
    }

    constexpr char BROADCAST = 1;
    setsockopt(sock, SOL_SOCKET, SO_BROADCAST, &BROADCAST, sizeof(BROADCAST));

    socket_set_blocking(sock, false);

    const uint32_t address = htonl(INADDR_ANY);
    const uint16_t wanted_port = game::port();
    uint16_t port = wanted_port;

    sockaddr_in server_addr{};
    server_addr.sin_family = AF_INET;
    server_addr.sin_addr.s_addr = address;

    constexpr auto MAX_SOCK_BIND_RETRIES = 10;
    int32_t retries = 0;
    do {
      server_addr.sin_port = htons(port++);
      if (++retries > MAX_SOCK_BIND_RETRIES) {
        if (game::is_server()) {
          game::println(
              "[WARNING] Ports {} to {} are all in use, so the server can't "
              "accept players. Close the other program or change net_port.",
              static_cast<uint32_t>(wanted_port),
              static_cast<uint32_t>(port - 2));
        }
        return;
      }
    } while (bind(sock, reinterpret_cast<sockaddr *>(&server_addr),
                  sizeof(server_addr)) == SOCKET_ERROR);

    bound_port = port - 1;
    game::println("[NET] Socket bound on port {}",
                  static_cast<uint32_t>(port - 1));
    if (game::is_server()) {
      if (bound_port != wanted_port) {
        print_port_in_use_warning(wanted_port, bound_port);
      }
    } else {
      *game::net::server_ip_socket = sock;
    }
  }
}

bool &socket_byte_missing() {
  thread_local bool was_missing{false};
  return was_missing;
}

uint8_t read_socket_byte_stub(game::net::msg::msg_t *msg) {
  bool &byte_missing = socket_byte_missing();
  byte_missing = msg->cursize >= sizeof(game::net::netsrc_t) &&
                 *reinterpret_cast<game::net::netsrc_t *>(msg->data) ==
                     game::net::netsrc_t::NS_NULL;
  if (byte_missing) {
    return +game::net::netsrc_t::SERVER | (+game::net::netsrc_t::SERVER << 4);
  }

  const auto _ = gsl_lite::finally([msg] { ++msg->data; });

  return game::net::msg::MSG_ReadByte(msg);
}

int32_t verify_checksum_stub(void * /*data*/, const int32_t length) {
  return length + (socket_byte_missing() ? 1 : 0);
}

void con_restricted_execute_buf_stub(game::LocalClientNum_t local_client_num,
                                     game::ControllerIndex_t controller_index,
                                     const char *buffer) {
  const command::remote_console_scope scope;
  game::cbuf::Cbuf_ExecuteBuffer(local_client_num, controller_index, buffer);
}

std::optional<MIB_IPADDRROW> find_bypassed_lan(const uint32_t ip) {
  ULONG size = 0;
  GetIpAddrTable(nullptr, &size, FALSE);
  std::vector<uint8_t> buffer(size);
  auto *table = reinterpret_cast<MIB_IPADDRTABLE *>(buffer.data());
  DWORD route = 0;
  if (GetIpAddrTable(table, &size, FALSE) != NO_ERROR ||
      GetBestInterface(ip, &route) != NO_ERROR) {
    return std::nullopt;
  }

  std::optional<MIB_IPADDRROW> lan;
  for (const MIB_IPADDRROW &row :
       std::span(table->table, static_cast<size_t>(table->dwNumEntries))) {
    if (row.dwAddr == ip) {
      return std::nullopt;
    }
    if (!row.dwMask || (row.wType & MIB_IPADDR_DISCONNECTED) ||
        (row.dwAddr & row.dwMask) != (ip & row.dwMask)) {
      continue;
    }
    if (row.dwIndex == route) {
      return std::nullopt;
    }
    lan = row;
  }
  return lan;
}

std::optional<MIB_IPADDRROW> get_bypassed_lan(const in_addr &to) {
  const uint8_t a = to.S_un.S_un_b.s_b1;
  const uint8_t b = to.S_un.S_un_b.s_b2;
  if (a != 10 && !(a == 172 && (b & 0xF0) == 16) && !(a == 192 && b == 168)) {
    return std::nullopt;
  }

  struct cached_route {
    std::optional<MIB_IPADDRROW> lan;
    std::chrono::steady_clock::time_point expires;
  };
  thread_local std::unordered_map<uint32_t, cached_route> routes;
  const auto now = std::chrono::steady_clock::now();
  if (const auto found = routes.find(to.S_un.S_addr);
      found != routes.end() && now < found->second.expires) {
    return found->second.lan;
  }
  if (routes.size() >= 64) {
    routes.clear();
  }
  const auto lan = find_bypassed_lan(to.S_un.S_addr);
  routes[to.S_un.S_addr] = {lan, now + 5s};
  return lan;
}

int32_t send_datagram(const char *data, const size_t length, sockaddr_in to) {
  const SOCKET s = *game::net::ip_socket;
  const int32_t size = static_cast<int32_t>(length);
  auto *address = reinterpret_cast<sockaddr *>(&to);
  const auto lan = get_bypassed_lan(to.sin_addr);
  if (!lan) {
    return sendto(s, data, size, 0, address, sizeof(to));
  }

  WSABUF content{static_cast<ULONG>(length), const_cast<char *>(data)};
  alignas(WSACMSGHDR) char control[WSA_CMSG_SPACE(sizeof(IN_PKTINFO))]{};
  WSAMSG message{address, sizeof(to), &content, 1, {sizeof(control), control},
                 0};
  WSACMSGHDR *header = WSA_CMSG_FIRSTHDR(&message);
  header->cmsg_level = IPPROTO_IP;
  header->cmsg_type = IP_PKTINFO;
  header->cmsg_len = WSA_CMSG_LEN(sizeof(IN_PKTINFO));
  auto *source = reinterpret_cast<IN_PKTINFO *>(WSA_CMSG_DATA(header));
  source->ipi_addr.S_un.S_addr = lan->dwAddr;
  source->ipi_ifindex = lan->dwIndex;

  DWORD sent = 0;
  return WSASendMsg(s, &message, 0, &sent, nullptr, nullptr) == 0
             ? static_cast<int32_t>(sent)
             : sendto(s, data, size, 0, address, sizeof(to));
}

int32_t bind_stub(const SOCKET s, const sockaddr *addr, const int32_t namelen) {
  sockaddr_in address{};
  if (addr->sa_family != AF_INET || std::cmp_less(namelen, sizeof(address))) {
    return bind(s, addr, namelen);
  }

  std::memcpy(&address, addr, sizeof(address));
  if (ntohs(address.sin_port) == game::port()) {
    address.sin_port = 0;
  }
  return bind(s, reinterpret_cast<const sockaddr *>(&address), sizeof(address));
}

const char *net_adr_to_string_stub(const game::net::netadr_t *address) {
  if (address->type != game::net::netadrtype_t::RAWIP) {
    return net_adr_to_string_hook.invoke<const char *>(address);
  }
  static thread_local game::net::netadr_str_t buffer{};
  address->toString(buffer);
  return buffer;
}

void com_error_oob_stub(const char *file, int32_t line, game::errorParm code,
                        [[maybe_unused]] const char *fmt, const char *error) {

  intptr_t caller_addr = reinterpret_cast<intptr_t>(_ReturnAddress());
  char buffer[1024]{};

  strscpy(buffer, error);

  std::string file_str = file == nullptr ? "unknown" : file;
  std::string log_str =
      utils::string::va("Com_Error_Oob called from 0x%p with file: \"%s\", "
                        "line: %d, code: %d,  message: \"%s\"\n",
                        caller_addr, file_str.c_str(), line,
                        static_cast<int32_t>(code), buffer, code);
  game::print("{}", log_str);
  game::com::Com_Error_(file, line, code, "%s", buffer);
}
} // namespace

void on(const std::string &command, const callback &callback) {
  callbacks[utils::string::to_lower(command)] = callback;
}

void send(const game::net::netadr_t &address, const std::string &command,
          const std::string &data, const char separator) {
  std::string packet = "\xFF\xFF\xFF\xFF";
  packet.append(command);
  packet.push_back(separator);
  packet.append(data);

  send_data(address, packet);
}

sockaddr_in convert_to_sockaddr(const game::net::netadr_t &address) {
  sockaddr_in to{};
  to.sin_family = AF_INET;
  to.sin_port = htons(address.port);
  to.sin_addr.S_un.S_addr = address.addr;
  return to;
}

void send_data(const game::net::netadr_t &address, const void *data,
               const size_t length) {
  send_datagram(static_cast<const char *>(data), length,
                convert_to_sockaddr(address));
}

void send_data(const game::net::netadr_t &address, const std::string &data) {
  send_data(address, data.data(), data.size());
}

game::net::netadr_t address_from_string(const std::string_view &address) {
  game::net::netadr_t addr{};
  addr.localNetID = game::net::netsrc_t::SERVER;

  if (!game::net::NET_StringToAdr(address.data(), &addr)) {
    addr.type = game::net::netadrtype_t::BAD;
    return addr;
  }

  if (addr.type == game::net::netadrtype_t::IP) {
    addr.type = game::net::netadrtype_t::RAWIP;
  }

  return addr;
}

void address_from_string_async(std::string address, resolvedAddrCallback_t cb) {
  scheduler::once([address = std::move(address),
                   cb = std::move(cb)]() { cb(address_from_string(address)); },
                  scheduler::pipeline::async);
}

game::net::netadr_t address_from_ip(const uint32_t ip, const uint16_t port) {
  game::net::netadr_t addr{};
  addr.localNetID = game::net::netsrc_t::SERVER;
  addr.type = game::net::netadrtype_t::RAWIP;
  addr.port = port;
  addr.addr = ip;

  return addr;
}

bool are_addresses_equal(const game::net::netadr_t &a,
                         const game::net::netadr_t &b) {
  if (a.type != b.type) {
    return false;
  }

  if (a.type != game::net::netadrtype_t::RAWIP &&
      a.type != game::net::netadrtype_t::IP) {
    return true;
  }

  return a.port == b.port && a.addr == b.addr;
}

bool is_ip_address(const game::net::netadr_t &addr) {
  return addr.type == game::net::netadrtype_t::IP ||
         addr.type == game::net::netadrtype_t::RAWIP;
}

bool is_connectable_address(const game::net::netadr_t &addr) {
  return is_ip_address(addr) && addr.addr != 0 && addr.ipv4.a != 0 &&
         addr.ipv4.a != 127 && addr.ipv4.a < 224 && addr.port >= 1024;
}

uint16_t get_bound_port() { return bound_port; }

std::string address_to_string(const game::net::netadr_t &addr) {
  if (!is_ip_address(addr)) {
    return {};
  }
  return utils::string::va("%u.%u.%u.%u:%hu", addr.ipv4.a, addr.ipv4.b,
                           addr.ipv4.c, addr.ipv4.d, addr.port);
}

int32_t net_sendpacket_stub(const game::net::netsrc_t sock,
                            const int32_t length, const char *data,
                            const game::net::netadr_t *to) {
  if (to->type != game::net::netadrtype_t::RAWIP) {
    game::println("NET_SendPacket: bad address type");
    return 0;
  }

  const SOCKET s = *game::net::ip_socket;
  if (s == 0u || sock > game::net::netsrc_t::MAXCLIENTS) {
    return 0;
  }

  sockaddr_in address{};
  address.sin_family = AF_INET;
  address.sin_port = htons(to->port);
  address.sin_addr.s_addr =
      htonl(((to->ipv4.c | ((to->ipv4.b | (to->ipv4.a << 8)) << 8)) << 8) |
            to->ipv4.d);

  const size_t size = static_cast<size_t>(length);

  std::vector<char> buffer{};
  buffer.resize(size + 1);
  buffer[0] = static_cast<char>((static_cast<uint32_t>(sock) & 0xF) |
                                ((+to->localNetID & 0xF) << 4));
  memcpy(buffer.data() + 1, data, size);

  return send_datagram(buffer.data(), buffer.size(), address);
}

template <game::forEachClientIterator_t &ForEachClientIterator>
void client_listing_command(const command::params &params) {
  std::string complete_listing = "{ ";
  size_t listed = 0;
  ForEachClientIterator([&complete_listing,
                         &listed](const game::sv::client_s &cl,
                                  game::ClientNum_t index) {
    if (listed) {
      complete_listing += ", ";
    }
    complete_listing += std::format("{}: {}", serialize(index), cl.serialize());
    listed++;
  });

  complete_listing += " }";

  const std::string_view complete_listing_view = complete_listing;
  game::trace("{}", complete_listing);

  constexpr size_t PRINT_CHUNK_SIZE = 255;
  for (size_t i = 0; i < complete_listing_view.length();
       i += PRINT_CHUNK_SIZE) {
    const size_t curr_chunk_size =
        std::min<size_t>(PRINT_CHUNK_SIZE, complete_listing_view.length() - i);
    if (curr_chunk_size) {
      const std::string_view chunk =
          complete_listing_view.substr(i, curr_chunk_size);
      game::print("{}", chunk.data());
    }
  }

  game::println(game::PrintOutput::STDOUT, "");
}

struct component final : generic_component {
  DEFINE_COMPONENT_NAME("network");

  void post_unpack() override {
    scheduler::loop(game::fragment_handler::clean, scheduler::pipeline::async,
                    5s);

    // don't increment data pointer to optionally skip socket byte
    utils::hook::nop(game::sys::Sys_GetPacket.offset(0x106), 4);

    // optionally read socket byte
    utils::hook::call(game::sys::Sys_GetPacket.offset(0xD3),
                      read_socket_byte_stub);

    // skip checksum verification
    utils::hook::call(game::sys::Sys_GetPacket.offset(0x111),
                      verify_checksum_stub);

    // don't add checksum to packet
    utils::hook::set<uint8_t>(game::net::NET_SendPacket.offset(0xEE), 0);

    // Recreate NET_SendPacket to increase max packet size
    // utils::hook::jump(game::select(0x1422b9240, 0x140596E40),
    // net_sendpacket_stub);

    // set initial connection state to challenging
    utils::hook::set<uint32_t>(
        game::cl::CL_ConnectFromLobby.offset(game::select(0x170, 0x154)),
        static_cast<uint32_t>(game::connstate_t::CHALLENGING));

    // don't kick clients without dw handle
    utils::hook::set<uint8_t>(game::select(0x1421F137D, 0x1405315F9), 0xEB);

    // Skip DW stuff in NetAdr_ToString
    utils::hook::set<uint8_t>(game::select(0x14211A432, 0x140515881), 0xEB);

    // netadrtype_t::IP -> netadrtype_t::RAWIP in NetAdr_ToString. This is the
    // cmp's 1 byte immediate, so a wider write overwrites the jne after it
    utils::hook::set<uint8_t>(
        game::select(0x14211A414, 0x140515864),
        static_cast<uint8_t>(game::net::netadrtype_t::RAWIP));

    if (game::is_server()) {
      utils::hook::call(game::net::NET_GetLocalAddrs.offset(0x127),
                        dw_server_port_stub);

      // Remove restrictions for rcon commands
      utils::hook::call(0x140538D5C_g,
                        con_restricted_execute_buf_stub); // SVC_RemoteCommand

      // intercept command handling
      utils::hook::call(0x14018E698_g, cl_dispatch_connectionless_packet_stub);
    } else {
      // Truncate error string to make sure there are no buffer overruns later
      utils::hook::call(game::select(0x14134D226, 0x0), com_error_oob_stub);

      // intercept command handling (client-side OOB dispatch)
      utils::hook::call(game::select(0x14134D166, 0x0),
                        utils::hook::assemble(handle_command_stub));

      // Disable `echo` command in `CL_DispatchConnectionlessPacket`
      utils::hook::set<uint8_t>(game::select(0x14134D11B, 0x0), 0xEB);

      if (game::is_client()) {
        utils::hook::jump(game::net::NET_GetDefaultPort.get(),
                          first_free_client_port);
      }
    }

    // TODO: Fix that
    // TODO: what was the prior TODO referring to?
    scheduler::once(create_ip_socket, scheduler::pipeline::main);

    net_adr_to_string_hook.create(game::select(0x14211A3B0, 0x140515800),
                                  net_adr_to_string_stub);

    // Demonware's socket retries other ports itself; keep net_port for ours.
    utils::hook::set(game::select(0x15AA6A38C, 0x14B4BD828), bind_stub);

    // Set cl_maxpackets to 100
    utils::hook::set<uint8_t>(game::select(0x1412ff362, 0x140177A32), 100 - 15);

    command::add("listBots",
                 &client_listing_command<game::foreach_test_client>);

    command::add("listConnected",
                 &client_listing_command<game::foreach_connected_client>);

    command::add("listActive",
                 &client_listing_command<game::foreach_active_client>);
  }
};
} // namespace network

REGISTER_COMPONENT(network::component)
