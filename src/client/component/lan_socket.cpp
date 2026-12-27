#include <std_include.hpp>

#include "lan_socket.hpp"

#include <utils/lan_address.hpp>

#include <algorithm>

namespace lan_socket {
namespace {
// Stops a flood of outside packets from holding up the caller. The rest are
// thrown away on the next calls
constexpr int MAX_DROPPED_PER_CALL = 256;

bool is_lan(const sockaddr *address, const int length) {
  if (address == nullptr || std::cmp_less(length, sizeof(sockaddr_in))) {
    return false;
  }

  sockaddr_in ipv4{};
  std::memcpy(&ipv4, address, sizeof(ipv4));
  // IPv6 is refused too: the game only plays over IPv4.
  // s_addr is in network byte order, is_lan takes host byte order
  return ipv4.sin_family == AF_INET &&
         utils::lan_address::is_lan(ntohl(ipv4.sin_addr.s_addr));
}
} // namespace

int send_to(const SOCKET s, const char *data, const int length, const int flags,
            const sockaddr *to, const int to_length) {
  if (!is_lan(to, to_length)) {
    return length;
  }
  return sendto(s, data, length, flags, to, to_length);
}

int send_broadcast(const SOCKET s, const char *data, const int length,
                   const uint16_t port) {
  sockaddr_in to{};
  to.sin_family = AF_INET;
  to.sin_port = htons(port);
  to.sin_addr.s_addr = htonl(INADDR_BROADCAST);
  return sendto(s, data, length, 0, reinterpret_cast<const sockaddr *>(&to),
                sizeof(to));
}

int receive_from(const SOCKET s, char *buffer, const int length,
                 const int flags, sockaddr *from, int *from_length) {
  for (int dropped = 0; dropped < MAX_DROPPED_PER_CALL; ++dropped) {
    // Kept separately, as the caller may not have asked for the sender
    sockaddr_storage sender{};
    int sender_length = sizeof(sender);
    const int result =
        recvfrom(s, buffer, length, flags,
                 reinterpret_cast<sockaddr *>(&sender), &sender_length);
    const int error = result == SOCKET_ERROR ? WSAGetLastError() : 0;
    // A packet too big for the buffer still arrived and has a sender
    if (error != 0 && error != WSAEMSGSIZE) {
      return result;
    }

    if (is_lan(reinterpret_cast<const sockaddr *>(&sender), sender_length)) {
      if (from != nullptr && from_length != nullptr) {
        std::memcpy(
            from, &sender,
            static_cast<size_t>(std::clamp(*from_length, 0, sender_length)));
        *from_length = sender_length;
      }
      WSASetLastError(error);
      return result;
    }

    if ((flags & MSG_PEEK) != 0) {
      // Peeking left the packet in the queue, so take it out
      char discarded = 0;
      recvfrom(s, &discarded, sizeof(discarded), 0, nullptr, nullptr);
    }
  }

  WSASetLastError(WSAEWOULDBLOCK);
  return SOCKET_ERROR;
}

int receive(const SOCKET s, char *buffer, const int length, const int flags) {
  int type = 0;
  int type_length = sizeof(type);
  if (getsockopt(s, SOL_SOCKET, SO_TYPE, reinterpret_cast<char *>(&type),
                 &type_length) == 0 &&
      type == SOCK_DGRAM) {
    return receive_from(s, buffer, length, flags, nullptr, nullptr);
  }
  return recv(s, buffer, length, flags);
}

int connect_to(const SOCKET s, const sockaddr *address, const int length) {
  if (!is_lan(address, length)) {
    WSASetLastError(WSAENETUNREACH);
    return SOCKET_ERROR;
  }
  return connect(s, address, length);
}
} // namespace lan_socket
