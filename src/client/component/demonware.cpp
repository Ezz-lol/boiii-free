#include <algorithm>
#include <std_include.hpp>

#include <loader/component_loader.hpp>

#include <utils/concurrency.hpp>
#include <utils/hook.hpp>
#include <utils/host_name.hpp>
#include <utils/memory.hpp>
#include <utils/printable.hpp>
#include <utils/thread.hpp>

#include <game/demonware/server_registry.hpp>
#include <game/demonware/servers/auth3_server.hpp>
#include <game/demonware/servers/lobby_server.hpp>
#include <game/demonware/servers/stun_server.hpp>
#include <game/demonware/servers/umbrella_server.hpp>

#include "lan_socket.hpp"
#include "localized_strings.hpp"

#define TCP_BLOCKING true
#define UDP_BLOCKING false

namespace demonware {
namespace {
static constinit std::atomic_bool exit_server{false};
static std::thread server_thread{};
static utils::concurrency::container<std::unordered_map<SOCKET, bool>>
    blocking_sockets{};
static utils::concurrency::container<std::unordered_map<SOCKET, tcp_server *>>
    socket_map{};
static server_registry<tcp_server> tcp_servers{};
static server_registry<udp_server> udp_servers{};
static std::unordered_map<void *, void *> original_imports{};

tcp_server *find_server(const SOCKET socket) {
  return socket_map.access<tcp_server *>(
      [&](const std::unordered_map<SOCKET, tcp_server *> &map) -> tcp_server * {
        return map.contains(socket) ? map.at(socket) : nullptr;
      });
}

bool socket_link(const SOCKET socket, const uint32_t address) {
  auto *server = tcp_servers.find(address);
  if (!server) {
    return false;
  }

  socket_map.access([&](std::unordered_map<SOCKET, tcp_server *> &map) {
    map[socket] = server;
  });

  return true;
}

void socket_unlink(const SOCKET socket) {
  socket_map.access([&](std::unordered_map<SOCKET, tcp_server *> &map) {
    if (map.contains(socket)) {
      map.erase(socket);
    }
  });
}

bool is_socket_blocking(const SOCKET socket, const bool def) {
  return blocking_sockets.access<bool>(
      [&](std::unordered_map<SOCKET, bool> &map) {
        return map.contains(socket) ? map[socket] : def;
      });
}

void remove_blocking_socket(const SOCKET socket) {
  blocking_sockets.access([&](std::unordered_map<SOCKET, bool> &map) {
    const auto entry = map.find(socket);
    if (entry != map.end()) {
      map.erase(entry);
    }
  });
}

void add_blocking_socket(const SOCKET socket, const bool block) {
  blocking_sockets.access(
      [&](std::unordered_map<SOCKET, bool> &map) { map[socket] = block; });
}

void server_main() {
  exit_server = false;

  while (!exit_server) {
    tcp_servers.frame();
    udp_servers.frame();
    std::this_thread::sleep_for(50ms);
  }
}

base_server *find_server(const char *name) {
  if (!name) {
    return nullptr;
  }

  if (base_server *server = tcp_servers.find(name)) {
    return server;
  }
  return udp_servers.find(name);
}

// Names Windows answers without asking a DNS server. Joining by IP and finding
// our own LAN address need them.
bool is_local_name(const char *name) {
  if (!name || utils::host_name::is_ipv4(name)) {
    return true;
  }

  char own_name[256]{};
  if (gethostname(own_name, sizeof(own_name) - 1) != 0) {
    own_name[0] = '\0';
  }
  return utils::host_name::is_this_pc(name, own_name);
}

// Every other name is answered with "host not found", so no lookup leaves this
// PC
void refuse_lookup(const std::string &name) {
  static utils::concurrency::container<utils::host_name::refused_names> logged;

  const std::string printable = utils::printable::text(name, 128);
  using report = utils::host_name::refused_names::report;
  switch (logged.access<report>([&](utils::host_name::refused_names &names) {
    return names.add(printable);
  })) {
  case report::NAME:
    printf("[ network ]: Refused to look up \"%s\"\n", printable.c_str());
    break;
  case report::LIMIT_REACHED:
    printf("[ network ]: Further refused names are not logged\n");
    break;
  case report::NOTHING:
    break;
  }
  WSASetLastError(WSAHOST_NOT_FOUND);
}

// Anything but ASCII becomes a question mark, so a wide name can't turn into
// one of the local names on the way
std::string narrow(const wchar_t *name) {
  std::string result;
  for (; name && *name; ++name) {
    result += *name < 0x80 ? static_cast<char>(*name) : '?';
  }
  return result;
}

namespace io {
int getaddrinfo_stub(const char *name, const char *service,
                     const addrinfo *hints, addrinfo **res) {
#ifndef NDEBUG
  printf("[ network ]: [getaddrinfo]: \"%s\" \"%s\"\n", name ? name : "",
         service ? service : "");
#endif

  const base_server *server = find_server(name);
  if (!server) {
    if (is_local_name(name)) {
      return getaddrinfo(name, service, hints, res);
    }

    refuse_lookup(name);
    *res = nullptr;
    return EAI_NONAME;
  }

  const auto address = utils::memory::get_allocator()->allocate<sockaddr>();
  const auto ai = utils::memory::get_allocator()->allocate<addrinfo>();

  auto in_addr = reinterpret_cast<sockaddr_in *>(address);
  in_addr->sin_addr.s_addr = server->get_address();
  in_addr->sin_family = AF_INET;

  ai->ai_family = AF_INET;
  ai->ai_socktype = SOCK_STREAM;
  ai->ai_addr = address;
  ai->ai_addrlen = sizeof(sockaddr);
  ai->ai_next = nullptr;
  ai->ai_flags = 0;
  ai->ai_protocol = 0;
  ai->ai_canonname = const_cast<char *>(name);

  *res = ai;

  return 0;
}

void freeaddrinfo_stub(addrinfo *ai) {
  if (!utils::memory::get_allocator()->find(ai)) {
    return freeaddrinfo(ai);
  }

  utils::memory::get_allocator()->free(ai->ai_addr);
  utils::memory::get_allocator()->free(ai);
}

int getpeername_stub(const SOCKET s, sockaddr *addr, socklen_t *addrlen) {
  auto *server = find_server(s);

  if (server) {
    auto in_addr = reinterpret_cast<sockaddr_in *>(addr);
    in_addr->sin_addr.s_addr = server->get_address();
    in_addr->sin_family = AF_INET;
    *addrlen = sizeof(sockaddr);

    return 0;
  }

  return getpeername(s, addr, addrlen);
}

int getsockname_stub(const SOCKET s, sockaddr *addr, socklen_t *addrlen) {
  auto *server = find_server(s);

  if (server) {
    auto in_addr = reinterpret_cast<sockaddr_in *>(addr);
    in_addr->sin_addr.s_addr = server->get_address();
    in_addr->sin_family = AF_INET;
    *addrlen = sizeof(sockaddr);

    return 0;
  }

  return getsockname(s, addr, addrlen);
}

hostent *gethostbyname_stub(const char *name) {
#ifndef NDEBUG
  if (name) {
    game::trace("[DW][network][gethostbyname] {}", name);
  }
#endif

  const base_server *server = find_server(name);
  if (!server) {
    if (!is_local_name(name)) {
      refuse_lookup(name);
      return nullptr;
    }

#pragma warning(push)
#pragma warning(disable : 4996)
    return gethostbyname(name);
#pragma warning(pop)
  }

  thread_local in_addr address{};
  address.s_addr = server->get_address();

  thread_local in_addr *addr_list[2]{};
  addr_list[0] = &address;
  addr_list[1] = nullptr;

  thread_local hostent host{};
  host.h_name = const_cast<char *>(name);
  host.h_aliases = nullptr;
  host.h_addrtype = AF_INET;
  host.h_length = sizeof(in_addr);
  host.h_addr_list = reinterpret_cast<char **>(addr_list);

  return &host;
}

// The emulated services are only looked up through the two functions above. The
// rest of the ways to resolve a name know no more than this PC itself.
int WSAAPI get_addr_info_w_stub(const wchar_t *name, const wchar_t *service,
                                const ADDRINFOW *hints, ADDRINFOW **res) {
  const std::string narrow_name = narrow(name);
  if (is_local_name(name ? narrow_name.c_str() : nullptr)) {
    return GetAddrInfoW(name, service, hints, res);
  }

  refuse_lookup(narrow_name);
  *res = nullptr;
  return EAI_NONAME;
}

int WSAAPI get_addr_info_ex_a_stub(const char *name, const char *, DWORD,
                                   GUID *, const void *, void **res, timeval *,
                                   OVERLAPPED *, void *, HANDLE *) {
  refuse_lookup(name ? name : "");
  *res = nullptr;
  return EAI_NONAME;
}

int WSAAPI get_addr_info_ex_w_stub(const wchar_t *name, const wchar_t *, DWORD,
                                   GUID *, const void *, void **res, timeval *,
                                   OVERLAPPED *, void *, HANDLE *) {
  refuse_lookup(narrow(name));
  *res = nullptr;
  return EAI_NONAME;
}

// Turns an address into text, which only asks a DNS server for the host name
int WSAAPI getnameinfo_stub(const sockaddr *addr, const socklen_t addrlen,
                            char *host, const DWORD host_size, char *service,
                            const DWORD service_size, const int flags) {
  return getnameinfo(addr, addrlen, host, host_size, service, service_size,
                     flags | NI_NUMERICHOST);
}

hostent *WSAAPI gethostbyaddr_stub(const char *, int, int) {
  refuse_lookup("(host name of an address)");
  return nullptr;
}

HANDLE WSAAPI wsa_async_get_host_by_name_stub(HWND, unsigned int,
                                              const char *name, char *, int) {
  refuse_lookup(name ? name : "");
  return nullptr;
}

HANDLE WSAAPI wsa_async_get_host_by_addr_stub(HWND, unsigned int, const char *,
                                              int, int, char *, int) {
  refuse_lookup("(host name of an address)");
  return nullptr;
}

BOOL WSAAPI wsa_connect_by_name_a_stub(SOCKET, char *name, char *, DWORD *,
                                       sockaddr *, DWORD *, sockaddr *,
                                       const timeval *, OVERLAPPED *) {
  refuse_lookup(name ? name : "");
  return FALSE;
}

BOOL WSAAPI wsa_connect_by_name_w_stub(SOCKET, wchar_t *name, wchar_t *,
                                       DWORD *, sockaddr *, DWORD *, sockaddr *,
                                       const timeval *, OVERLAPPED *) {
  refuse_lookup(narrow(name));
  return FALSE;
}

int WSAAPI wsa_lookup_service_begin_stub(void *, DWORD, HANDLE *) {
  refuse_lookup("(Winsock service lookup)");
  return SOCKET_ERROR;
}

DWORD WINAPI dns_query_a_stub(const char *name, WORD, DWORD, void *,
                              void **results, void **) {
  refuse_lookup(name ? name : "");
  if (results) {
    *results = nullptr;
  }
  return DNS_ERROR_RCODE_NAME_ERROR;
}

DWORD WINAPI dns_query_w_stub(const wchar_t *name, WORD, DWORD, void *,
                              void **results, void **) {
  refuse_lookup(narrow(name));
  if (results) {
    *results = nullptr;
  }
  return DNS_ERROR_RCODE_NAME_ERROR;
}

DWORD WINAPI dns_query_ex_stub(void *, void *, void *) {
  refuse_lookup("(DnsQueryEx)");
  return DNS_ERROR_RCODE_NAME_ERROR;
}

int connect_stub(const SOCKET s, const struct sockaddr *addr, const int len) {
  if (len == sizeof(sockaddr_in)) {
    const sockaddr_in *const in_addr =
        reinterpret_cast<const sockaddr_in *>(addr);
    if (socket_link(s, in_addr->sin_addr.s_addr)) {
      return 0;
    }
  }

  return lan_socket::connect_to(s, addr, len);
}

int closesocket_stub(const SOCKET s) {
  remove_blocking_socket(s);
  socket_unlink(s);

  return closesocket(s);
}

int send_stub(const SOCKET s, const char *buf, const int len, const int flags) {
  tcp_server *server = find_server(s);

  if (server != nullptr) {
    server->handle_input(buf, len);
    return len;
  }

  return send(s, buf, len, flags);
}

int recv_stub(const SOCKET s, char *buf, const int len, const int flags) {
  tcp_server *server = find_server(s);

  if (server != nullptr) {
    if (server->pending_data()) {
      return static_cast<int>(server->handle_output(buf, len));
    }
    WSASetLastError(WSAEWOULDBLOCK);
    return -1;
  }

  return lan_socket::receive(s, buf, len, flags);
}

int sendto_stub(const SOCKET s, const char *buf, const int len, const int flags,
                const sockaddr *to, const int tolen) {
  const sockaddr_in *in_addr = reinterpret_cast<const sockaddr_in *>(to);
  udp_server *server = udp_servers.find(in_addr->sin_addr.s_addr);

  if (server != nullptr) {
    server->handle_input(buf, len, {s, to, tolen});
    return len;
  }

  return lan_socket::send_to(s, buf, len, flags, to, tolen);
}

int recvfrom_stub(const SOCKET s, char *buf, const int len, const int flags,
                  struct sockaddr *from, int *fromlen) {
  // Not supported yet
  if (is_socket_blocking(s, UDP_BLOCKING)) {
    return lan_socket::receive_from(s, buf, len, flags, from, fromlen);
  }

  size_t result = 0;
  udp_servers.for_each([&](udp_server &server) {
    if (server.pending_data(s)) {
      result =
          server.handle_output(s, buf, static_cast<size_t>(len), from, fromlen);
    }
  });

  if (result != 0u) {
    return static_cast<int>(result);
  }

  return lan_socket::receive_from(s, buf, len, flags, from, fromlen);
}

int select_stub(const int nfds, fd_set *readfds, fd_set *writefds,
                fd_set *exceptfds, struct timeval *timeout) {
  if (exit_server) {
    return select(nfds, readfds, writefds, exceptfds, timeout);
  }

  auto result = 0;
  std::vector<SOCKET> read_sockets;
  std::vector<SOCKET> write_sockets;

  socket_map.access([&](std::unordered_map<SOCKET, tcp_server *> &sockets) {
    for (auto &s : sockets) {
      if (readfds) {
        if (FD_ISSET(s.first, readfds)) {
          if (s.second->pending_data()) {
            read_sockets.push_back(s.first);
            FD_CLR(s.first, readfds);
          }
        }
      }

      if (writefds) {
        if (FD_ISSET(s.first, writefds)) {
          write_sockets.push_back(s.first);
          FD_CLR(s.first, writefds);
        }
      }

      if (exceptfds) {
        if (FD_ISSET(s.first, exceptfds)) {
          FD_CLR(s.first, exceptfds);
        }
      }
    }
  });

  if ((!readfds || readfds->fd_count == 0) &&
      (!writefds || writefds->fd_count == 0)) {
    timeout->tv_sec = 0;
    timeout->tv_usec = 0;
  }

  result = std::max(select(nfds, readfds, writefds, exceptfds, timeout), 0);

  for (const SOCKET &socket : read_sockets) {
    if (readfds != nullptr) {
      FD_SET(socket, readfds);
      result++;
    }
  }

  for (const SOCKET &socket : write_sockets) {
    if (writefds != nullptr) {
      FD_SET(socket, writefds);
      result++;
    }
  }

  return result;
}

int ioctlsocket_stub(const SOCKET s, const long cmd, u_long *argp) {
  if (static_cast<unsigned long>(cmd) == (FIONBIO)) {
    add_blocking_socket(s, *argp == 0);
  }

  return ioctlsocket(s, cmd, argp);
}
} // namespace io

bool try_register_hook(const std::string &library, const std::string &process,
                       void *stub) {
  const utils::nt::library game_module{};
  const std::optional<std::pair<void *, void *>> result =
      utils::hook::iat(game_module, library, process, stub);
  if (!result) {
    return false;
  }

#ifndef NDEBUG
  game::trace("Registering demonware hook {}: {:p} -> {:p}", process,
              result->first, result->second);
#endif
  original_imports[result->first] = result->second;
  return true;
}

void register_hook(const std::string &process, void *stub) {
  if (!try_register_hook("wsock32.dll", process, stub) &&
      !try_register_hook("WS2_32.dll", process, stub)) {
    throw std::runtime_error("Failed to hook: " + process);
  }
}

// The game may import none of these. They are here so that no way to look up a
// name is left open.
void register_lookup_hooks() {
  const auto winsock = [](const char *process, void *stub) {
    if (!try_register_hook("wsock32.dll", process, stub)) {
      try_register_hook("WS2_32.dll", process, stub);
    }
  };
  winsock("GetAddrInfoW", io::get_addr_info_w_stub);
  winsock("GetAddrInfoExA", io::get_addr_info_ex_a_stub);
  winsock("GetAddrInfoExW", io::get_addr_info_ex_w_stub);
  winsock("getnameinfo", io::getnameinfo_stub);
  winsock("gethostbyaddr", io::gethostbyaddr_stub);
  winsock("WSAAsyncGetHostByName", io::wsa_async_get_host_by_name_stub);
  winsock("WSAAsyncGetHostByAddr", io::wsa_async_get_host_by_addr_stub);
  winsock("WSAConnectByNameA", io::wsa_connect_by_name_a_stub);
  winsock("WSAConnectByNameW", io::wsa_connect_by_name_w_stub);
  winsock("WSALookupServiceBeginA", io::wsa_lookup_service_begin_stub);
  winsock("WSALookupServiceBeginW", io::wsa_lookup_service_begin_stub);

  try_register_hook("dnsapi.dll", "DnsQuery_A", io::dns_query_a_stub);
  try_register_hook("dnsapi.dll", "DnsQuery_UTF8", io::dns_query_a_stub);
  try_register_hook("dnsapi.dll", "DnsQuery_W", io::dns_query_w_stub);
  try_register_hook("dnsapi.dll", "DnsQueryEx", io::dns_query_ex_stub);
}

const char *get_ffotd_name() { return "core_ffotd_tu32_593"; }
} // namespace

struct component final : generic_component {
  DEFINE_COMPONENT_NAME("demonware");

  component() {
    udp_servers.create<stun_server>("stun.us.demonware.net");
    udp_servers.create<stun_server>("stun.eu.demonware.net");
    udp_servers.create<stun_server>("stun.jp.demonware.net");
    udp_servers.create<stun_server>("stun.au.demonware.net");

    tcp_servers.create<auth3_server>("ops3-pc-auth3.prod.demonware.net");
    tcp_servers.create<lobby_server>("ops3-pc-lobby.prod.demonware.net");
    tcp_servers.create<umbrella_server>("prod.umbrella.demonware.net");
  }

  void post_load() override {
    register_hook("send", io::send_stub);
    register_hook("recv", io::recv_stub);
    register_hook("sendto", io::sendto_stub);
    register_hook("recvfrom", io::recvfrom_stub);
    register_hook("connect", io::connect_stub);
    register_hook("select", io::select_stub);
    register_hook("closesocket", io::closesocket_stub);
    register_hook("ioctlsocket", io::ioctlsocket_stub);
    register_hook("gethostbyname", io::gethostbyname_stub);
    register_hook("getaddrinfo", io::getaddrinfo_stub);
    register_hook("freeaddrinfo", io::freeaddrinfo_stub);
    register_hook("getpeername", io::getpeername_stub);
    register_hook("getsockname", io::getsockname_stub);
    register_lookup_hooks();
  }

  void post_unpack() override {
    server_thread =
        utils::thread::create_named_thread("Demonware", server_main);

    utils::hook::set<uint8_t>(game::select(0x1428C4AF9, 0x1407D5879),
                              0x0); // CURLOPT_SSL_VERIFYPEER
    utils::hook::set<uint8_t>(game::select(0x15ce1c127, 0x1407D5865),
                              0xAF); // CURLOPT_SSL_VERIFYHOST

    // HTTPS -> HTTP
    utils::hook::copy_string(game::select(0x1430395A0, 0x140EE4C68),
                             "http://prod.umbrella.demonware.net");

    if (game::is_client()) {
      // HTTPS -> HTTP
      utils::hook::set<uint8_t>(game::select(0x1430396CC, 0x0), 0x0);
      // HTTPS -> HTTP
      utils::hook::copy_string(game::select(0x143039288, 0x0),
                               "http://%s:%d/auth/");

      utils::hook::set<uint32_t>(
          game::select(0x141EB8030, 0x0),
          0xC3D08948); // Skip publisher file signature stuff
      utils::hook::call(game::select(0x141EB7A6C, 0x0),
                        get_ffotd_name); // Return unlocalized ffotd name
      utils::hook::set<uint64_t>(game::select(0x141EF7D80, 0x0),
                                 0xC300000001B8); // Kill LPC_File_SafeWrite
      utils::hook::set<uint64_t>(game::select(0x141EF69B0, 0x0),
                                 0xC300000001B8); // Kill LPC_DeleteStale

      utils::hook::set<uint8_t>(
          game::select(0x141DFDF8B, 0x0),
          0xEB); // Release un-handled reportReward spamming loop

      localized_strings::override("MENU_CONNECTING_DW",
                                  "Emulating Online Service");
    }
  }

  void pre_destroy() override {
    exit_server = true;
    if (server_thread.joinable()) {
      server_thread.join();
    }

    for (const auto &import : original_imports) {
      utils::hook::set(import.first, import.second);
    }
  }
};
} // namespace demonware

REGISTER_COMPONENT(demonware::component)
