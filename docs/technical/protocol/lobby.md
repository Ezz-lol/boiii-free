# Lobby protocol

This document describes the packets BOIII clients, hosts and dedicated servers
exchange to join party and game lobbies on the local network, and to
authenticate players. It describes the protocol, not a particular
implementation. The code in `src/client/component` (`party.cpp`, `nat.cpp`,
`auth.cpp`, `profile_infos.cpp`, `getinfo.cpp`, `lan_discovery.cpp`) is the
reference implementation if you need more detail.

No other computer takes part. Nothing announces a host to a server on the
internet, so a joiner finds the host by asking the local network
([Finding games](#finding-games)) or needs its IP address.

The engine's own lobby protocol (the packets the game sends once two lobbies can
reach each other) is not covered here. This protocol only gets the two sides
talking and hands the engine what it needs to start its own lobby join.

## Roles

- **Host**: a player whose party or game lobby others can join.
- **Joiner**: a player joining a host, either a party or a match.
- **Server**: a running match, either a dedicated server or a player-hosted
  listen server.

## Packet format

Every packet is a single UDP datagram sent from the game's socket:

```
FF FF FF FF <command> <separator> <payload>
```

- `<command>` is ASCII and matched case-insensitively.
- `<separator>` is one byte, a space unless stated otherwise.
- `<payload>` is everything after the separator, up to the end of the datagram.

Payloads come in two styles:

- **Text**: fields separated by whitespace. A trailing name field may contain
  spaces and runs to the end of the payload.
- **Binary**: little-endian integers and length-prefixed strings. A
  length-prefixed string is a `uint32` byte count followed by that many bytes.

Packets from outside the local network are dropped before any of this is read,
and none are sent there.

### Common fields

| Field                 | Format                                       |
| --------------------- | -------------------------------------------- |
| Endpoint              | `a.b.c.d:port` (IPv4).                       |
| XUID (in `lobbyHost`) | Hexadecimal, no prefix.                      |
| Hex blob              | Bytes as lowercase hex, two digits per byte. |

### Fragmented packets

Binary payloads larger than one datagram (`connect`, `profileInfo`) are split
into fragments. Each fragment's payload is:

| Type     | Field                                                   |
| -------- | ------------------------------------------------------- |
| `uint64` | Fragment id, the same for every fragment of one message |
| `uint32` | Fragment count, 1 to 100                                |
| `uint32` | Index of this fragment, starting at 0                   |
| bytes    | Up to 1024 bytes of the message                         |

The receiver keeps fragments per sender address and fragment id, and passes the
message on once every index has arrived. Incomplete messages are dropped after
about 5 seconds.

## Overview

### Hosting

A party is closed until its host opens it, with the party button in the lobby
and start menus or the `party_open` console command. `party_open` on its own
switches between open and closed, `party_open 1` and `party_open 0` set it. The
button shows **PARTY IS OPEN** or **PARTY IS CLOSED**, and the `party_open` dvar
holds the same state. A closed party answers no `lobbyJoin`.

The switch covers the party in the menus. A match the player hosts can always be
joined by address while it runs, as before. If that is not wanted, set a
[network password](#network-password), which covers both.

### Joining by IP address

`connect <address>[:<port>]` in the console and the server browser both take
this path. The port defaults to 27017.

1. `connect_stub` (`party.cpp`) turns the text into an address in the
   background. Host names are not looked up (see [Host names](#host-names)). It
   stops with a message if the address is invalid or outside the local network.
2. `connect_finish` remembers the address as the one being joined and
   `query_server` sends it `getInfo` with a random challenge. Only an
   `infoResponse` from that address with that challenge counts. Without one, the
   join fails.
3. `handle_connect_query_response` checks that both games run the same version.
   If `net_password` is `1`, the joiner proves the password first.
4. `join_queried_server` reads `lobby` and `mapname`. If `lobby` is empty while
   the host is in the menus, its party is closed, and the player is told to ask
   the host to open it. If a mod or map is missing, the join waits until it is
   installed.
5. `connect_in_mode` switches the game mode and then depends on `lobby`:
   - `party` or `game`: `join_match_lobby` (`nat.cpp`) waits up to 20 seconds
     for the joiner's own party lobby, which the menus create, and sends
     `lobbyJoin`. The host checks it in `receive_lobby_join` and answers
     `lobbyHost`. The joiner hands that to the engine in `join_lobby`, with
     `LobbyJoin_Begin`, `LobbyJoin_Add` and `LobbyJoin_Finalize`. From then on
     the engine talks to the host with its own lobby packets.
   - empty: the address is a dedicated server or a match without a lobby. The
     joiner connects to it as described below.
6. If the host never answers `lobbyJoin`, a `game` join connects to the match
   directly, and a `party` join ends with a message.

### Following the party to a server

When a party host connects to a server, it sends `lobbyFollow` to its members.
Their players are asked whether to go along. The host waits up to 5 seconds for
members to leave its party and then connects without them. Once it is in the
match it asks one more time.

### Connecting to a server

When a player connects to a running match (directly or after a lobby join), the
joiner authenticates with `getchallenge`, `getChallengeResponse` and `connect`.
The server then tells every player the XUIDs of everyone else with `playerXuid`
and shares player profiles with `profileInfo`.

## Peer packets (host and joiner)

### `lobbyJoin` (joiner to host)

```
lobbyJoin match <xnaddr>
```

- `match` is a fixed word. Who may join is decided by the party switch and the
  network password, not by a secret in this packet.
- `<xnaddr>` is the joiner's 37-byte engine address (`XNADDR`), hex encoded.
- **Sent**: when the host's `infoResponse` had a non-empty `lobby`, and in the
  background by players on a dedicated server, whose lobby lists who is in the
  match. The joiner must already have its own party lobby, so it sends this from
  the multiplayer or zombies menu.
- **Host handling**:
  - Ignored unless the first field is `match`, the host has a joinable lobby (an
    open party or a running match), and the sender's address is usable: IPv4,
    port 1024 or higher, and on the local network. Loopback is allowed.
  - Ignored if the host has a network password and the sender has not proved it
    knows it (see [Network password](#network-password)).
  - If the host itself plays in somebody else's match, replies `lobbyGame` with
    that match's address.
  - Otherwise it remembers that the joiner's `XNADDR` maps to the sender's
    endpoint, so the engine's later lobby packets reach the joiner, and replies
    `lobbyHost` describing its game lobby if it has one, or its party lobby
    otherwise.
- If the joiner gets no reply within 4 seconds, the join fails. For a server
  that advertised `lobby` as `game`, the joiner connects to the server directly
  instead.

### `lobbyHost` (host to joiner)

```
lobbyHost match <xuid> <xnaddr> <security id> <security key> <lobby> c:<mod>:<map>:<usermap id>:<mod hash>:<usermap hash> <name>
```

| Field            | Meaning                                                                                                                                                                      |
| ---------------- | ---------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `<xuid>`         | Host's XUID, hex.                                                                                                                                                            |
| `<xnaddr>`       | Host's 37-byte `XNADDR`, hex.                                                                                                                                                |
| `<security id>`  | 8-byte lobby security id, hex.                                                                                                                                               |
| `<security key>` | 16-byte lobby security key, hex.                                                                                                                                             |
| `<lobby>`        | `party` or `game`.                                                                                                                                                           |
| `c:...`          | Content the joiner needs: mod publisher id, map name, usermap publisher id, and the content hashes of the mod and usermap. Empty fields are left empty, for example `c::::`. |
| `<name>`         | Host's name, to the end of the packet.                                                                                                                                       |

- **Joiner handling**:
  - Ignored unless it answers the joiner's pending `lobbyJoin` (from the address
    that was sent to).
  - When joining a game lobby, if the host runs a different mod, the joiner
    skips the lobby and connects to the match directly.
  - The joiner checks it has the mod and usermap in the host's version. If not,
    the join stops with a message that names the missing or different item.
    Nothing is downloaded. If the joiner has the mod but another one is loaded,
    it switches mods and rejoins.
  - Otherwise it maps the host's `XNADDR` to the host's endpoint and starts the
    engine's lobby join with the host's XUID, name, security id, key and
    address, into the host's party or game lobby.

### `lobbyGame` (host to joiner)

```
lobbyGame match <endpoint>
```

- **Effect**: the host is playing in the match at `<endpoint>`. The joiner
  connects there if the address is on the local network and has a port of 1024
  or higher, and to the host itself otherwise.
- **Joiner handling**: ignored unless it answers the joiner's pending
  `lobbyJoin`. Also ignored if that request was the one sent in the background
  while playing on a server, so a server can't move its players elsewhere.

### `lobbyFollow` (party host to members)

```
lobbyFollow <endpoint>
```

- **Sent**: when a party host with members connects to a server.
- **Member handling**: this packet never moves a player by itself.
  - Ignored unless it comes from the host of the party or game lobby the member
    is in (the address that sent its `lobbyHost`, and the XUID the engine still
    has as that lobby's host), and `<endpoint>` is a usable address on the local
    network. Members who are in a match, or lead a party of their own, ignore
    it.
  - Asks the player, showing the host's name (printable ASCII only, without
    colour codes, at most 32 characters), its address and the server's address.
  - At most one question is open at a time, and there are at least 30 seconds
    between two. It never replaces another question on screen. After a "No", the
    same host is ignored for 2 minutes.
  - On "Yes", checks again that the member is still in that lobby, then joins
    the server by the same path as `connect`.

## Server packets

### `getInfo` and `infoResponse`

The standard server query. These keys matter for joining:

- `lobby`: `party` for an open party and `game` for a match with a game lobby,
  which are joined with `lobbyJoin`. Empty otherwise. A joiner connects to a
  running dedicated server directly, whatever this says.
- `modId`, `mapname` and `usermapId`: the server's mod and map, which the joiner
  must already have. Names that are not safe as a folder name are refused.
- `modHash` and `usermapHash`: hashes of the size and of parts of each file. The
  join stops if they differ from the joiner's, or if the host sends none for a
  mod or usermap that the joiner has. They show different versions, not
  tampering.
- `modBuilt` and `usermapBuilt`: when the files were built, only used to say
  which version is newer.
- `net_password`: `1` if the host has a network password, `0` otherwise. Nothing
  derived from the password is sent.

`getInfo` carries a challenge, which the reply repeats as `challenge`. It is 1
to 64 letters, digits or `-`. The host does not answer anything else, or anyone
outside the local network.

#### Finding games

The server browser (`lan_discovery.cpp`) broadcasts `getInfo` to
`255.255.255.255` on ports 27017 to 27026, the ports a host tries in turn. The
challenge is `lan-` and 16 random bytes in lowercase hex, new for each scan. A
join uses 8 random bytes in hex without the prefix.

- **Host**: the prefix marks the request as a scan. It is only answered if
  `sv_lanDiscoverable` is on and there is a running match or an open party.
  Scans and other requests have separate rate limits, in total and per IP
  address (`request_gate` in `utils/lan_discovery.hpp`). A reply is many times
  longer than its request and the sender's address can be forged, so one host
  sends a victim at most 6 replies a second, after a burst of 13.
- **Client**: starts at most one scan every 3 seconds. A reply counts if it
  arrives within 2 seconds from a local address that isn't this PC's loopback,
  from port 1024 or higher, is at most 2048 bytes long and has exactly the
  scan's challenge. Only then is the rest read, checked and cleaned. A scan
  accepts 64 servers, and 4 per IP address.
- Servers added with `lan_add` are asked one by one with an ordinary challenge,
  so they show up even if they don't answer scans. An address found both ways is
  listed once.
- Nothing in a reply proves who sent it. Any device on the network sees the
  broadcast and can answer it, also with a forged address.

### Network password

If `getInfo` returned `net_password` as `1`, the joiner proves it knows the
password before sending `lobbyJoin` or `getchallenge`:

```
netPasswordRequest <nonce>                 (joiner to host)
netPasswordChallenge <nonce> <challenge>   (host to joiner)
netPasswordProof <nonce> <proof>           (joiner to host)
netPasswordResult <nonce> <1 or 0>         (host to joiner)
```

- `<nonce>` is 16 random bytes the joiner picks for each attempt, and
  `<challenge>` is 32 random bytes from the host. Both are hex blobs.
- `<proof>` is the hex HMAC-SHA-256, keyed with the password, of these bytes in
  order:

| Bytes | Field                                                          |
| ----- | -------------------------------------------------------------- |
| 32    | The ASCII text `boiii net_password v1 join proof`              |
| 16    | The nonce                                                      |
| 32    | The challenge                                                  |
| 4     | The host's IP the joiner connected to, in network byte order   |
| 2     | The host's port the joiner connected to, in network byte order |

- **Joiner**: repeats its current packet every 500 ms, and gives up after 5
  seconds. It only answers the first challenge, from the host it is joining.
- **Host**: keeps one challenge per sender address and port, valid for 10
  seconds and for a single proof. A repeated request with the same nonce gets
  the same challenge. An IP address gets at most 10 challenges a minute, and at
  most 64 can be open at once. Requests over a limit get no answer.
- The host works out the proof with its own address, as reached by that joiner,
  so a proof made for another host is refused.
- Once accepted, the sender's address and port can join until it has not been
  seen joining for 12 hours, or the host's password changes. The host checks
  this before handling `lobbyJoin`, `connect`, and the engine's lobby join
  request and member info messages.

### `getchallenge` (client to server)

```
getchallenge
```

- **Sent**: while the client is connecting to a server, every 3 seconds until it
  gets a challenge. A client with two local players sends it once and uses the
  challenge for both, because the server keeps one challenge per address.
- **Server handling**: replies `getChallengeResponse` with the challenge it
  issued to that address. A challenge stays valid for 10 minutes; after that,
  the next request gets a new one.

### `getChallengeResponse` (server to client)

```
getChallengeResponse <32 bytes>
```

The payload is 32 raw random bytes, not text.

- **Client handling**: stores the challenge and moves every connecting local
  client from the challenging state to the connecting state, which sends
  `connect`.

### `connect` (client to server, fragmented)

The reassembled message:

| Type    | Field                                                                  |
| ------- | ---------------------------------------------------------------------- |
| string  | The player's ECC public key                                            |
| string  | Signature of the 32-byte challenge, made with the matching private key |
| `int32` | Profile version                                                        |
| string  | Profile data                                                           |
| string  | The engine's connect info string                                       |

- **Server handling**:
  - If the server has a network password and the sender has not proved it knows
    it, replies `error Network password required` to each fragment.
  - Verifies the signature against the challenge it issued to the sender. On
    failure it replies `error Bad signature`.
  - Reads `xuid` from the info string. It must equal the hash of the public key,
    so a player can't claim someone else's XUID. Otherwise `error Bad XUID`.
  - Reads `name`. It must not be empty or contain `%`, `~` or characters outside
    printable ASCII. Otherwise `error Bad name`.
  - Stores the profile and sends it to the other players (`profileInfo`), lets
    the engine connect the player, then sends out XUIDs (`playerXuid`).

### `playerXuid` (server to clients)

| Type     | Field         |
| -------- | ------------- |
| `int32`  | Client number |
| `uint64` | XUID          |

- **Sent**: when a player connects. The server sends the new player's entry to
  every connected client, and sends the new player one packet per client already
  connected. Bots and the server's own local players are skipped.
- **Client handling**: only accepted from the server the client is connected to,
  and only when the client isn't running a server itself. Stores the XUID for
  that client number, which is how clients know the XUIDs of other players.

### `profileInfo` (server to clients, fragmented)

| Type     | Field           |
| -------- | --------------- |
| `uint64` | XUID            |
| `int32`  | Profile version |
| string   | Profile data    |

- **Sent**: when a player connects, to everyone, and to the new player for every
  profile the server already has.
- **Client handling**: only accepted from the connected server. Stores the
  profile for that XUID.

## Host names

The game asks for the addresses of several online services. The ones BOIII
emulates are answered inside the process (`demonware.cpp`). Numeric IPv4
addresses, `localhost` and this PC's own name are passed to Windows, which
answers them without a DNS server. Every other name gets "host not found", and
is logged once. This includes the names of other PCs on the network, so join
them by IP address.
