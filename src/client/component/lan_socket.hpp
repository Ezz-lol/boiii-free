#pragma once

#include <std_include.hpp>

// Every socket call that can carry traffic goes through these. They refuse any
// address outside the LAN ranges in utils/lan_address.hpp, for both the engine
// (whose Winsock imports the demonware component replaces) and our own packets
namespace lan_socket {
// Sends to a LAN address. Anything else is dropped but reported as sent, the
// way a lost UDP packet would be
int send_to(SOCKET s, const char *data, int length, int flags,
            const sockaddr *to, int to_length);

// Broadcasts to every PC on the local network. Broadcast is only reachable
// through this function, because send_to refuses it as a destination and
// receive_from refuses it as a sender
int send_broadcast(SOCKET s, const char *data, int length, uint16_t port);

// Behaves like recvfrom, except that packets from outside the LAN are thrown
// away as if they had never arrived
int receive_from(SOCKET s, char *buffer, int length, int flags, sockaddr *from,
                 int *from_length);

// Behaves like recv. Only a datagram socket can hold packets from someone it
// isn't connected to, so those go through receive_from
int receive(SOCKET s, char *buffer, int length, int flags);

// Fails with WSAENETUNREACH for anything but a LAN address
int connect_to(SOCKET s, const sockaddr *address, int length);
} // namespace lan_socket
