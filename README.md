# BOIII Free Audited: Call of Duty® Black Ops III Client

[![github](https://img.shields.io/badge/GitHub-Repository-blue)](https://github.com/GP-Development/boiii-free-audited)

BOIII Free Audited is an independent project for offline and LAN play. It is
forked from [Ezz BOIII](https://github.com/Ezz-lol/boiii-free) and is not
affiliated with or supported by its team. See
[Origin and Attribution](#origin-and-attribution).

---

> [!NOTE]
>
> Feel free to open up Pull requests 😑

---

## Table of Contents

- [About BOIII](#about-boiii)
- [Client Download](#client-download)
- [Prerequisites](#prerequisites)
- [Install Instructions](#install-instructions)
- [Launcher](#launcher)
- [Loading Mods & Custom Maps](#loading-mods--custom-maps)
- [Command Line Arguments](#command-line-arguments)
- [Hosting a Dedicated Server](#hosting-a-dedicated-server)
  - [Requirements](#requirements)
  - [Server Setup](#server-setup)
  - [Connecting](#connecting)
- [Zombies Server Setup](#zombies-server-setup)
- [Compile from Source](#compile-from-source)
- [GSC Scripting Additions](#gsc-scripting-additions)
- [Hardening Tasks](#hardening-tasks)
- [Origin and Attribution](#origin-and-attribution)
- [Credits](#credits)
- [Disclaimer](#disclaimer)

---

## About BOIII

BOIII Free Audited, or BOIII for short, is a free, community-driven modification
for Call of Duty: Black Ops III that enhances the multiplayer and zombies
experience.

**Key Features:**

- 🌐 Local network play, with a server browser or by IP address
- 🎮 Full multiplayer & zombies support
- 🗺️ Custom maps and mods support
- 🔧 Dedicated server hosting
- 🎨 Loads maps and mods from your Steam Workshop subscriptions

---

## Client Download

Use a `boiii.exe` built from this repository, not one from upstream's releases.
Upstream's build replaces itself and its data files with whatever its server
sends.

This build has no updater and does not download its own files. To update, build
the version you want and install its `data` folder with it.

**Quick Links:**

- 🐛
  [Report Issues](https://github.com/GP-Development/boiii-free-audited/issues)

> [!WARNING]
>
> The issue tracker is public. Don't attach crash dumps: they can hold private
> data, such as your identity key, player name and file paths.

---

## Prerequisites

- **Operating System:** Windows 10/11 (64-bit)
- **Game Files:** Call of Duty: Black Ops III installation
- **Storage:** ~60GB free space (for full game + DLC)
- **Required:** Steam

---

## Install Instructions

1. **Install** the `data` folder to `%LOCALAPPDATA%\boiii\data` by hand. See
   [docs/installing-data.md](docs/installing-data.md).
2. **Place** `boiii.exe` in your Call of Duty: Black Ops III game directory
3. **Run** `boiii.exe`
4. **Play!** 🎮

If the data files are missing, or `BlackOps3.exe` is a version this build does
not support, BOIII says so and stops. For the second case, use **Verify
integrity of game files** in Steam.

> [!TIP]
>
> The default Steam installation path is usually:
> `C:/Program Files (x86)/Steam/steamapps/common/Call of Duty Black Ops III`

---

## Where Can I Get the Game?

### Option 1: Steam

Purchase and download from
[Steam Store](https://store.steampowered.com/app/311210/Call_of_Duty_Black_Ops_III/)
💰

---

## Launcher

`boiii.exe` opens the launcher, a window styled like an old monochrome monitor.
It has no web page, opens no links and downloads nothing. You can:

- Set your player name.
- Switch launch options on or off. The line at the bottom explains the one you
  point at. For any other option, use a shortcut with
  [command line arguments](#command-line-arguments); the launcher passes them
  on.
- See which maps and mods are installed, including the maps of the game and its
  DLC. **ADDED ONLY** hides those and shows only what you added. Load them from
  the game's menu.
- Choose green or amber, and turn the screen effects off.

The pictures are copies that the game saved in
`%LOCALAPPDATA%\boiii\cache\mod_previews`. The launcher never opens a picture
that came with a map or mod, so a new one shows `[ NO SIGNAL ]` until the game
has started once with it installed. The game's own maps always show it.

Press **Launch** or Enter to start the game, and **Exit** or Esc to close the
window. Tab and the arrow keys move between the controls, and Space presses the
selected one. The name and options are saved when you launch, and the color and
effects as soon as you change them. `-launch` skips the window, which also helps
if Direct3D 11 doesn't work. All game settings, such as graphics and key binds,
are in the game itself. The launcher does not read or change them.

**Developer console** and **Allow cheats** are off unless you turn them on here
or with `-console` and `-cheats`. You can also allow cheats in the game's
settings, but only until you close the game. While cheats are off, the speed,
gravity, game speed and infinite ammo settings are locked too.

---

## Loading Mods & Custom Maps

> [!TIP]
>
> **Default Workshop Location (Steam):**
> `C:/Program Files (x86)/Steam/steamapps/workshop/content/311210/`
>
> BOIII finds what the Steam client downloads there. It downloads nothing
> itself, and a host can't send you maps or mods.

**Installation Steps:**

1. **Get Mods/Maps**
   - Subscribe to them on the Steam Workshop. BOIII loads them from Steam's
     folder, so you can skip the steps below
   - Or copy them from a friend and check the copy, see
     [docs/sharing-maps.md](docs/sharing-maps.md)

2. **Create Folders** (if they don't exist):

   ```
   Call of Duty Black Ops III/
     ├─ mods/
     └─ usermaps/
   ```

3. **Place Files:**
   - **Mods:** Extract to `mods/` folder
     - Example: `mods/zombie_mod_v2/zone/`
     - The folder structure should be: `mods/[MOD_NAME]/zone/`
   - **Custom Maps:** Extract to `usermaps/` folder
     - Example: `usermaps/zm_castle/zone/`
     - The folder structure should be: `usermaps/[MAP_NAME]/zone/`

4. **Launch BOIII** and select your mod/map from the menu! 🎮

> [!IMPORTANT]
>
> **For Workshop Downloads from Steam:**
>
> - Workshop items are in numbered folders (e.g., `311210/1234567890/`)
> - The files are directly inside that folder. Copy them into
>   `usermaps/[MAP_NAME]/zone/` or `mods/[MOD_NAME]/zone/`

**Troubleshooting:**

- If parts of a mod don't work, it may need file access or DLLs. These are
  blocked unless you trust the mod: see
  [docs/trusting-mods.md](docs/trusting-mods.md)
- If a map doesn't load, verify the folder structure matches
  `[type]/[name]/zone/`
- If joining a game stops with a message about a missing or different map or
  mod, get the same version as the host: see
  [docs/sharing-maps.md](docs/sharing-maps.md)

---

## Command Line Arguments

Launch BOIII with these arguments for extra features:

| Argument              | Description                                                                                                                                                                                                                                  |
| :-------------------- | :------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `-dedicated`          | Launch as a dedicated server.                                                                                                                                                                                                                |
| `-nosteam`            | Bypass Steam entirely.                                                                                                                                                                                                                       |
| `-nointro`            | Skip intro videos.                                                                                                                                                                                                                           |
| `-windowed`           | Launch in windowed mode.                                                                                                                                                                                                                     |
| `-borderless`         | Launch in borderless fullscreen mode.                                                                                                                                                                                                        |
| `-noflipmodel`        | Keep the game's original presentation in windowed and borderless mode.                                                                                                                                                                       |
| `-safe`               | Launch in safe mode (disable mods).                                                                                                                                                                                                          |
| `-console`            | Allow typing commands, in the in-game console (`~`) and in the console window. Without it the in-game console stays closed and the window only shows messages. A dedicated server always takes commands.                                     |
| `-nologs`             | Disable all patches to developer console.                                                                                                                                                                                                    |
| `-fulllogs`           | Disable console buffer size limit.                                                                                                                                                                                                           |
| `-port XXXX`          | Set server port (default: 27017).                                                                                                                                                                                                            |
| `-launch`             | Start the game immediately, without showing the launcher.                                                                                                                                                                                    |
| `-headless`           | Run in headless mode (no GUI).                                                                                                                                                                                                               |
| `-nouiscripts`        | Disable BOIII custom UI scripts, so the game uses its own menus (or a mod's).                                                                                                                                                                |
| `-trimlogs`           | Trim or rotate old log files on startup.                                                                                                                                                                                                     |
| `-keep-launcher`      | Keep the launcher window open after starting the game.                                                                                                                                                                                       |
| `-ultrawide`          | Enable ultrawide UI scaling. Note: this is unstable and commonly breaks UI alignment where implemented assuming <= 1920x1080 aspect ratio.                                                                                                   |
| `-cheats`             | Enable cheat dvar modification and cheat command execution. Note: usage when hosting a private match in client or when running dedicated server allows non-host players to execute cheat commands (e.g. `god`, `noclip`) - use with caution. |
| `-noconsole`          | Hide the external console window without disabling logs.                                                                                                                                                                                     |
| `-nobranding`         | Disable BOIII watermark and console prefix.                                                                                                                                                                                                  |
| `-nocinematics`       | Disable playing all cinematics.                                                                                                                                                                                                              |
| `-log-script-errors`  | Log all script errors, regardless of severity or `developer` dvar value.                                                                                                                                                                     |
| `-noratelimit`        | Disable rate limiting in dedicated server.                                                                                                                                                                                                   |
| `-quiet-crash`        | On crash, disable message box and minidump directory popups.                                                                                                                                                                                 |
| `-mitigatepacketspam` | In dedicated server, attempt to reduce unnecessary reliable command packets sent by some custom maps' scripts. Fixes Kowloon and Daybreak client load-in failures.                                                                           |
| `-nosnd`              | Disable attempt to load and use sound assets in dedicated server.                                                                                                                                                                            |
| `-dump`               | Dump game or server executable to file in containing directory after Arxan unpack.                                                                                                                                                           |
| `-disable-loadlib`    | Disable loading DLLs via `package.loadlib` in Lua, even for trusted mods. Can fix compatibility with mods that load DLLs that apply conflicting engine modifications.                                                                        |

**Example:**

```bash
boiii.exe -nointro -console
```

> [!WARNING]
>
> The `-headless` option may not behave correctly on non-server systems.

---

## Hosting a Dedicated Server

### Requirements

- ✅
  [Visual C++ 2015-2022 Redistributable](https://aka.ms/vs/17/release/vc_redist.x64.exe)
- ✅ Text editor ([VS Code](https://code.visualstudio.com/),
  [Notepad++](https://notepad-plus-plus.org/), or
  [Sublime Text](https://www.sublimetext.com/))
- ✅ A PC on the same local network as the players
- ✅ Basic technical knowledge

### Initial Configuration

#### Plutainer

[Plutainer](https://github.com/Ayymoss/Plutainer) provides a Docker image
containing the base dedicated server installation and configuration. If you are
setting up a server for the first time, usage of Plutainer should be the fastest
and overall preferred approach.

#### Manual

**For detailed server setup instructions, check out:** 🔗
[BO3 Server Installer by framilano](https://github.com/framilano/BlackOps3ServerInstaller)

**Quick Steps:**

1. **Download** BO3 Unranked Dedicated Server from Steam (Tools section)

2. **Add BOIII files** to your server directory, and
   [install the data folder](docs/installing-data.md) for the Windows account
   that runs the server

3. **Configure server settings:**
   - Edit `zone/dedicated.cfg`
   - Set server name, map rotation, game mode
   - Configure player count and rules

4. **Setup firewall rules:**
   - Follow [docs/firewall.md](docs/firewall.md), which allows the game on your
     own network only

5. **Launch server:**

   ```bash
   boiii.exe -dedicated
   ```

6. **Monitor** the console for any errors

   The server doesn't update maps or mods. Everyone needs the same version as
   the server, so update both together: see
   [docs/sharing-maps.md](docs/sharing-maps.md).

### Connection

Open the **server browser** from the lobby menu. It works without internet, and
lists the games it finds on your network together with the servers you added
with `lan_add IP:PORT`. Favorites and recent servers have their own tabs. A PC
shows up while it hosts a match or has its party open, and uses a port from
27017 to 27026. If a game is missing, for example because your PC has several
network adapters, join it by IP address or add it with `lan_add`.

> [!WARNING]
>
> Any device on your network can pretend to be a server, under any name. The
> list is a convenience, not proof of who is hosting. See
> [Finding games](docs/firewall.md#finding-games).

Or join by IP address:

- Turn on **Developer console** in the launcher, or start with `-console`
- Open console (press `~`)
- Type: `/connect IP:PORT`

For example: `/connect 192.168.1.100:27017`

Nothing announces a game to the internet. To keep your games out of the server
browsers on your own network too, set **Visible on Local Network** to disabled
under **BOIII SETTINGS > GAME**, or `sv_lanDiscoverable` to `0`. For a dedicated
server, put `set sv_lanDiscoverable 0` in its config file. Players can still
join by IP address.

To let others join you before a match starts, open your party with the **PARTY
IS CLOSED** button in the lobby, or type `/party_open` in the console (needs
**Developer console**). Your party is closed until you do. A match you host can
always be joined by IP address.

Only games on the local network can be joined. Internet and VPN addresses are
refused, see [docs/firewall.md](docs/firewall.md).

> [!TIP]
>
> Find your local IP: Press `Win + R`, type `cmd`, then type `ipconfig`

---

## Zombies Server Setup

Hosting Zombies requires additional files that don't come with the dedicated
server package.

### Required Files

Copy these from your full game installation to your dedicated server:

**Common Zombies Files:**

```
zone/en_zm_patch.ff
zone/en_zm_common.ff
zone/zm_patch.ff
zone/zm_common.fd
zone/zm_common.ff
zone/zm_levelcommon.ff
```

**Map-Specific Files (Example: Shadows of Evil):**

```
zone/en_zm_zod.ff
zone/en_zm_zod_patch.ff
zone/zm_zod.ff
zone/zm_zod_patch.ff
```

### Installation

1. **Copy files** from `Call of Duty Black Ops III/zone/` to your server's
   `zone/` folder
2. **Repeat** for each map you want to host
3. **Skip** `.xpak` files if you are launching with the `-nosnd` flag enabled.

> [!NOTE]
>
> If the server crashes on startup, check `console_mp.log` for missing zone
> files

**Common Maps:**

- `zm_zod` - Shadows of Evil
- `zm_factory` - The Giant
- `zm_castle` - Der Eisendrache
- `zm_island` - Zetsubou No Shima
- `zm_stalingrad` - Gorod Krovi
- `zm_genesis` - Revelations

---

## Compile from Source

GitHub Actions is the only supported way to build this fork. You don't need to
install any build tools.

1. Open the **Actions** tab of your copy of this repository on GitHub. In a new
   fork, enable workflows first.
2. Select **Build**, then **Run workflow**.
3. When the run finishes, download **boiii-Release** from the **Artifacts**
   section.
4. Check the download against the SHA-256 hashes on the run page.

[docs/building.md](docs/building.md) explains each step and lists every build
tool with its version, hash and source.

To check formatting before you commit, install clang-format 22, StyLua 2.6.0 and
Yarn, then run `scripts/unix/install-hooks.sh` or
`scripts/win/install-hooks.ps1`.

---

## GSC Scripting Additions

This project supports loading raw GSC code with a more relaxed syntax and adds
extra utility functions to make scripting and mod development easier.

For the full guide and examples, see
[docs/gsc-scripting.md](docs/gsc-scripting.md).

---

## Hardening Tasks

This fork aims for a secure, fully working **offline LAN** multiplayer game.
Optional security tasks, with a recommended implementation order, are in
[docs/hardening-tasks](docs/hardening-tasks/README.md).

---

## Origin and Attribution

This project is a fork of [Ezz BOIII](https://github.com/Ezz-lol/boiii-free),
taken from its `v3.1.0` release (commit `4e60eb52`). Ezz BOIII in turn builds on
BOIII, started by [momo5502](https://github.com/momo5502). Most of the client's
code is their work and their contributors'. The Git history keeps the original
authors.

Since the fork, this project has removed internet features, hardened the build
and replaced the launcher and branding. It is developed and supported on its
own. Problems with it belong in this repository, not with the upstream team.

It is distributed under the [GNU General Public License v3.0](LICENSE), like the
project it comes from. Some internal names still say `ezz`, on purpose: see
[docs/branding.md](docs/branding.md).

---

## Credits

- The Ezz BOIII developers and contributors, including XFrozedyX, Level and Adam
  Killam
- momo5502 and the contributors to the original BOIII
- [Likeicareaboutit](https://github.com/Likeicareaboutit) - Original Steam
  Workshop Downloader (no longer included)
- [framilano](https://github.com/framilano) - BO3 Server Installer

---

## Disclaimer

This software has been created purely for the purposes of academic research and
to preserve access to Call of Duty: Black Ops III multiplayer and zombies modes.
It is not intended to be used to harm others or violate any terms of service.

**Project maintainers are not responsible or liable for misuse of the software.
Use responsibly.**

This is a non-profit, community-driven project. We do not condone piracy. If you
enjoy the game, please consider supporting the developers by purchasing it
legally.
