# Playing on the local network only

The game only talks to PCs on the local network. This page explains what it
refuses by itself, how it finds games, how to add Windows Firewall as a second
layer, and what the network password does and does not protect.

## What the game refuses

Every address is checked where packets are sent and received
(`src/client/component/lan_socket.cpp`). Only these are allowed:

- `10.0.0.0/8`
- `172.16.0.0/12`
- `192.168.0.0/16`
- `169.254.0.0/16`
- `127.0.0.0/8` (this PC)

Anything else is dropped silently, including VPN addresses such as Tailscale's
`100.64.0.0/10`. The game can broadcast to the local network to find hosts, but
never accepts a packet that claims to come from the broadcast address.

The check goes by the sender's address. It cannot tell a real local address from
a forged one, or your own network from a stranger's. On public Wi-Fi everyone
else there counts as local. That is what the firewall rules below are for.

## Finding games

The server browser broadcasts a question to the local network, at most once
every 3 seconds, and lists who answers within 2 seconds.

**Any device on the network can answer, or pretend to be your server.** It can
use any name, map and even another PC's address. The list is a convenience, not
proof of who is hosting. If a familiar name asks for a password you did not
expect, check its IP address first: the game's own password is sent to whoever
you join. The [network password](#network-password) is not, though a fake host
can still use the attempt to test guesses.

What the game does about it:

- An answer only counts if it comes from a local address, repeats the random
  number of the current question and arrives in time. Everything else is dropped
  before the rest of it is read. The number stops anyone who can't see the
  question. Every device on the same network can see it.
- The list takes at most 64 answers, and at most 4 from one address. Names and
  descriptions are cut to 63 characters and lose colour codes, control
  characters and symbols that mean something to the game. Non-Latin letters are
  lost too.
- A listed server does nothing by itself. Nothing is joined or loaded until you
  choose to join.

When you host, your PC only answers while there is something to join: a running
match or an open party. The answer includes the server's name, map, game type,
mod, player count and the host's game ID. Answers are limited to 20 a second,
and one a second per address after a burst of 3. Joining by IP address has its
own limit of 100 a second, and 5 a second per address after a burst of 10, so
searching can't get in the way of joining. Someone who forges many local
addresses, or the address of the player who wants to join, still can.

### Not showing up

Set **Visible on Local Network** to disabled under **BOIII SETTINGS > GAME**, or
`sv_lanDiscoverable` to `0`. The setting is saved. It is on by default because
it hides little: it is what lets friends find your game, and the same details
are given to anyone who asks your IP address directly.

Turning it off only stops answers to the server browser. Joining by IP address
starts with the same kind of question without the browser's mark, and that is
still answered. **So it does not hide the PC from someone who tries every
address, or who leaves out the mark.** To decide who can join, set a
[network password](#network-password). To stop other devices from reaching the
game at all, use the firewall.

## Windows Firewall rules

Run these in PowerShell as administrator. Change the path in the first line to
where your `boiii.exe` is, and run that line again whenever you open a new
window. The rules follow the path, so add them again if you move the file.

```powershell
$exe = "C:\Games\Call of Duty Black Ops III\boiii.exe"
```

### 1. Remove broader rules

The first time a game hosts, Windows asks whether to allow it and may add rules
that also cover public networks. Those would still let others in, so remove
every existing rule for the exe first:

```powershell
$filters = Get-NetFirewallApplicationFilter | Where-Object Program -eq $exe
foreach ($filter in $filters) {
    Remove-NetFirewallRule -Name $filter.InstanceID
}
```

### 2. Let players in from your own network only

This allows UDP to the game from the same subnet, and only while Windows treats
the network as private:

```powershell
New-NetFirewallRule -DisplayName "BOIII LAN in" -Direction Inbound -Program $exe -Protocol UDP -Profile Private -RemoteAddress LocalSubnet -Action Allow
```

Windows blocks everything else coming in by default, and with this rule in place
it should not ask about the game again. If it does ask and you choose
**Cancel**, Windows may add blocking rules, which win over this one. Repeat
steps 1 to 3 if others can no longer join.

Check that your home network is set to private, and that public Wi-Fi is not:

```powershell
Get-NetConnectionProfile
Set-NetConnectionProfile -InterfaceAlias "Ethernet" -NetworkCategory Private
```

### 3. Keep the game off the internet

This blocks the game from reaching every internet address, over any protocol and
on any network. The list is every unicast IPv4 address outside the ranges above,
plus public IPv6:

```powershell
New-NetFirewallRule -DisplayName "BOIII block internet out" -Direction Outbound -Program $exe -Profile Any -Action Block -RemoteAddress @(
  "1.0.0.0-9.255.255.255",
  "11.0.0.0-126.255.255.255",
  "128.0.0.0-169.253.255.255",
  "169.255.0.0-172.15.255.255",
  "172.32.0.0-192.167.255.255",
  "192.169.0.0-223.255.255.255",
  "2000::/3"
)
```

It only covers `boiii.exe`. Steam is a separate program and keeps its own
access. The engine looks up no host names, see
[Host names](technical/protocol/lobby.md#host-names).

### Checking and removing the rules

```powershell
Get-NetFirewallRule -DisplayName "BOIII*"

Remove-NetFirewallRule -DisplayName "BOIII LAN in"
Remove-NetFirewallRule -DisplayName "BOIII block internet out"
```

The game no longer asks the router to open a port. If yours still forwards one
to this PC for the game, by hand or through UPnP, remove it.

## Network password

Set the same `net_password` on every PC that plays together, before the host
opens their lobby:

```
net_password "several unrelated words"
```

The password is never sent. The host sends a random challenge, and the joining
game answers with an HMAC-SHA-256 that needs the password. The host checks the
answer and refuses anyone without a valid one, both in the lobby and when they
connect to the match. Each challenge works once, for one address, for 10
seconds, and an address gets at most 10 a minute. Once accepted, a player can
rejoin from the same address and port for 12 hours, or until the password
changes.

What it does not do:

- **Guessing offline:** someone who can watch the traffic, or whose game you try
  to join, gets a challenge and its answer. They can then test guesses against
  it on their own hardware, as fast as it allows. Use a long password that is
  used nowhere else. A short or common one can be found quickly.
- **Encryption:** game traffic itself is not encrypted or signed. The password
  controls who can join. It does not stop someone who can already read or forge
  traffic on your network from interfering with a match, or posing as a player
  who was let in.
- **A host leaving:** if the host leaves and the lobby moves to someone else,
  that player's PC has not checked the others yet. If it refuses them, connect
  to it by IP address.
- **Storage:** the game may save the password as plain text in its config file.

It is separate from the game's own password (`g_password`), which is not
protected this way.

## Remote admin

RCON has been removed, because it sent its password without encryption. The game
ignores RCON packets, and tools that need it, such as IW4MAdmin, do not work.
Type commands into the server's own console instead.
