# Ezz BOIII ☄️: Call of Duty® Black Ops III Client

[![discord](https://img.shields.io/badge/dynamic/json?url=https%3A%2F%2Fdiscord.com%2Fapi%2Finvites%2Fezz%3Fwith_counts%3Dtrue&query=%24.approximate_member_count&label=members&logo=discord&logoColor=white&color=5865F2)](https://dc.ezz.lol)
[![website](https://img.shields.io/badge/Website-ezz.lol-f97316)](https://ezz.lol)
[![forum](https://img.shields.io/badge/Forum-forum.ezz.lol-8b5cf6)](https://forum.ezz.lol)
[![github](https://img.shields.io/badge/GitHub-Repository-blue)](https://github.com/Ezz-lol/boiii-free)

![Ezz BOIII](docs/images/banner.jpg)

---

> [!NOTE]
>
> Feel free to open up Pull requests 😑

---

## Table of Contents

- [About BOIII](#about-boiii)
- [Client Download](#client-download)
- [Prerequisites](#prerequisites)
- [Getting the Game](#getting-the-game)
- [Install Instructions](#install-instructions)
  - [Playing Offline](#playing-offline)
- [Loading Mods & Custom Maps](#loading-mods--custom-maps)
  - [Mod Stacker](#mod-stacker)
- [Workshop Downloader](#workshop-downloader)
- [Command Line Arguments](#command-line-arguments)
- [Playing with Friends](#playing-with-friends)
- [Hosting a Dedicated Server](#hosting-a-dedicated-server)
  - [Requirements](#requirements)
  - [Server Setup](#server-setup)
  - [Connecting](#connecting)
- [Zombies Server Setup](#zombies-server-setup)
- [Compile from Source](#compile-from-source)
- [GSC Scripting Additions](#gsc-scripting-additions)
- [Credits](#credits)
- [Disclaimer](#disclaimer)

---

## About BOIII

BOIII is a free, community-driven modification for Call of Duty: Black Ops III
that enhances the multiplayer and zombies experience.

**Key Features:**

- 🌐 Cross-platform server browser
- 🎮 Full multiplayer & zombies support
- 🗺️ Custom maps and mods support
- 🔧 Dedicated server hosting
- 🎨 Steam Workshop integration

![The Ezz BOIII launcher](docs/images/launcher-home.jpg)

![In-game Zombies lobby](docs/images/ingame-zombies-lobby.jpg)

---

## Client Download

**Latest Release:**
[Download BOIII Client](https://github.com/Ezz-lol/boiii-free/releases/latest)

**Available Downloads:**

- `boiii.exe` - Main BOIII client executable
- Source code available on GitHub

**Quick Links:**

- 📖 [Full Installation Guide](https://forum.ezz.lol/topic/5/bo3-guide)
- 💬 [Discord Community](https://dc.ezz.lol)
- 🐛 [Report Issues](https://github.com/Ezz-lol/boiii-free/issues)

---

## Prerequisites

- **Operating System:** Windows 10/11 (64-bit)
- **Game:** Call of Duty: Black Ops III installed through Steam
- **Storage:** ~60GB free space (for full game + DLC)
- **Required:** Steam

---

## Getting the Game

Ezz BOIII runs on top of your Steam copy of Black Ops III. You can get it from
the
[Steam Store](https://store.steampowered.com/app/311210/Call_of_Duty_Black_Ops_III/).
Once it's installed, follow the [Install Instructions](#install-instructions).

If you run into trouble, join our [Discord](https://dc.ezz.lol) and ask for
help!

---

## Install Instructions

1. **Download** the latest `BOIII.exe` from
   [Releases](https://github.com/Ezz-lol/boiii-free/releases/latest)
2. **Place** the executable in your Call of Duty: Black Ops III game directory
3. **Run** `BOIII.exe`
4. **Play!** 🎮

> [!TIP]
>
> The default Steam installation path is usually:
> `C:/Program Files (x86)/Steam/steamapps/common/Call of Duty Black Ops III`

### Playing Offline

`boiii.exe` contains all of its own files, so it also starts on a PC without an
internet connection, even the first time. You can download it elsewhere and copy
it over.

The PC still needs:

- Black Ops III and Steam installed. Steam doesn't have to be online.
- The `BlackOps3.exe` version BOIII supports. If Steam updated the game to a
  newer one, BOIII offers to download the right version, and only that step
  needs the internet. Do it once while you're online.
- The Microsoft Edge WebView2 Runtime for the launcher. Windows 11 and
  up-to-date Windows 10 already have it.

The server browser, friends, and the Workshop need an internet connection.

When it's online, BOIII replaces itself with the latest official release. Start
it with `-noupdate` to keep the `boiii.exe` you have, for example one you built
yourself, or turn off **Check for updates on launch** in the launcher settings.

---

## Loading Mods & Custom Maps

> [!TIP]
>
> **Default Workshop Location (Steam):** >
> `C:/Program Files (x86)/Steam/steamapps/workshop/content/311210/`
>
> **BOIII comes with a built-in Workshop Downloader** - see the
> [Workshop Downloader](#workshop-downloader) section!

**Installation Steps:**

1. **Download Mods/Maps**

   - Use the built-in BOIII Workshop Downloader
   - Or copy from your Steam Workshop folder
   - Or use external workshop downloaders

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

4. **Launch Ezz BOIII** and select your mod/map from the menu! 🎮

> [!IMPORTANT]
>
> **For Workshop Downloads from Steam:**
>
> - Workshop items are in numbered folders (e.g., `311210/1234567890/`)
> - Copy the entire numbered folder
> - Rename it to match the mod/map name if needed
> - Make sure the `zone/` folder is inside

**Troubleshooting:**

- If a mod shows "unsafe Lua" warning, launch with `-unsafe-lua` argument
- If a map doesn't load, verify the folder structure matches
  `[type]/[name]/zone/`
- Check [forum.ezz.lol](https://forum.ezz.lol/topic/5/bo3-guide) for detailed
  guides

---

### Mod Stacker

BOIII can load several mods at once. Open **Mods** from the main menu, add the
mods you want and set their load order. When two mods change the same thing, the
one higher in the list wins. Press **Load All** to apply.

![In-game mod stacker](docs/images/ingame-mod-stacker.jpg)

---

## Workshop Downloader

**BOIII has a built-in Steam Workshop Downloader!** 🎉

You can download Steam Workshop content directly through the BOIII client,
without subscribing to each item on Steam.

| Browse and download                                 | Manage your library                               |
| --------------------------------------------------- | ------------------------------------------------- |
| ![Workshop page](docs/images/launcher-workshop.jpg) | ![Library page](docs/images/launcher-library.jpg) |

The same Workshop browser is also available in-game from the main menu, with
search, filters and a download queue:

![In-game Workshop](docs/images/ingame-workshop.jpg)

**How to use:**

1. Launch `boiii.exe`
2. Navigate to the Workshop Downloader section
3. Enter the Workshop ID or URL
4. Download directly to your game folder

**External Tool (Alternative):** If you prefer a standalone tool, check out
[BOIIIWD by faroukbmiled](https://github.com/faroukbmiled/BOIIIWD)

**Finding Workshop IDs:**

- Go to any Steam Workshop item page
- Look at the URL: `steamcommunity.com/sharedfiles/filedetails/?id=XXXXXXXXX`
- The numbers after `id=` are the Workshop ID

---

## Command Line Arguments

Launch BOIII with these arguments for extra features:

| Argument              | Description                                                                                                                                                                                                                                  |
| :-------------------- | :------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `-unsafe-lua`         | Allow mods to use unsafe Lua functions (required for some mods like All-Around Enhancement).                                                                                                                                                 |
| `-unsafe-gsc-network` | Allow GSC scripts to use HTTP and MySQL on your game. Always allowed on dedicated servers.                                                                                                                                                   |
| `-dedicated`          | Launch as a dedicated server.                                                                                                                                                                                                                |
| `-nointro`            | Skip intro videos.                                                                                                                                                                                                                           |
| `-windowed`           | Launch in windowed mode.                                                                                                                                                                                                                     |
| `-borderless`         | Launch in borderless fullscreen mode.                                                                                                                                                                                                        |
| `-noflipmodel`        | Keep the game's original presentation in windowed and borderless mode.                                                                                                                                                                       |
| `-safe`               | Launch in safe mode (disable mods).                                                                                                                                                                                                          |
| `-console`            | Enable developer console.                                                                                                                                                                                                                    |
| `-nologs`             | Disable all patches to developer console.                                                                                                                                                                                                    |
| `-fulllogs`           | Disable console buffer size limit.                                                                                                                                                                                                           |
| `-port XXXX`          | Set server port (default: 27017).                                                                                                                                                                                                            |
| `-launch`             | Start the game immediately, skipping some launcher UI and pre-checks.                                                                                                                                                                        |
| `-noupdate`           | Disable automatic updates (not recommended).                                                                                                                                                                                                 |
| `-no-mod-update`      | Dedicated server: don't update the `fs_game` Workshop mod on startup.                                                                                                                                                                        |
| `-update`             | Force enable updates (including host binary in debug builds).                                                                                                                                                                                |
| `-norelaunch`         | Skip automatic relaunch after updates.                                                                                                                                                                                                       |
| `-headless`           | Run in headless mode (no GUI).                                                                                                                                                                                                               |
| `-noplugins`          | Disable plugin load.                                                                                                                                                                                                                         |
| `-nouiscripts`        | Disable EZZ custom UI scripts, so the game uses its own menus (or a mod's).                                                                                                                                                                  |
| `-plugins`            | Load additional plugins from the `plugins/` directory.                                                                                                                                                                                       |
| `-trimlogs`           | Trim or rotate old log files on startup.                                                                                                                                                                                                     |
| `-keep-launcher`      | Keep the launcher process running after starting the game.                                                                                                                                                                                   |
| `-ultrawide`          | Enable ultrawide UI scaling. Note: this is unstable and commonly breaks UI alignment where implemented assuming <= 1920x1080 aspect ratio.                                                                                                   |
| `-cheats`             | Enable cheat dvar modification and cheat command execution. Note: usage when hosting a private match in client or when running dedicated server allows non-host players to execute cheat commands (e.g. `god`, `noclip`) - use with caution. |
| `-noconsole`          | Hide the external console window without disabling logs.                                                                                                                                                                                     |
| `-nobranding`         | Disable EZZ watermark and console prefix.                                                                                                                                                                                                    |
| `-nocinematics`       | Disable playing all cinematics.                                                                                                                                                                                                              |
| `-log-script-errors`  | Log all script errors, regardless of severity or `developer` dvar value.                                                                                                                                                                     |
| `-noratelimit`        | Disable rate limiting in dedicated server.                                                                                                                                                                                                   |
| `-quiet-crash`        | On crash, disable message box and minidump directory popups.                                                                                                                                                                                 |
| `-mitigatepacketspam` | In dedicated server, attempt to reduce unnecessary reliable command packets sent by some custom maps' scripts. Fixes Kowloon and Daybreak client load-in failures.                                                                           |
| `-nosnd`              | Disable attempt to load and use sound assets in dedicated server.                                                                                                                                                                            |
| `-dump`               | Dump game or server executable to file in containing directory after Arxan unpack.                                                                                                                                                           |
| `-disable-loadlib`    | Disable loading DLLs via `package.loadlib` in Lua. Can fix compatibility with mods that load DLLs that apply conflicting engine modifications.                                                                                               |

**Example:**

```bash
boiii.exe -nointro -console -unsafe-lua
```

> [!WARNING]
>
> The `-unsafe-lua` argument is **required** for certain mods that need to
> modify the UI, menus, or game scripts (like All-Around Enhancement Mod). Only
> use this with trusted mods!
>
> The `-headless` option may not behave correctly on non-server systems.

---

## Playing with Friends

You don't need a VPN or port forwarding to play with friends. Use the built-in
friends system instead:

![Friends page](docs/images/launcher-friends.jpg)

1. **Add each other.** In the launcher, open **Friends** and send a request with
   your friend's code (or their name while they're online). They accept it in
   the launcher or in game under **Social > Requests**.
2. **The host opens their party.** Select **Party is closed** to switch it to
   **Party is open**. It's in **Social > Manage Party**, the lobby menu and the
   pause menu.
3. **Join your friend.** Use **Social > Friends**, the **Friends** tab of the
   **Server Browser**, the **Join** button in the launcher or **Join** on
   Discord. You can join while they're in a lobby or mid-match.
4. **Or invite them.** Select your friend in **Social > Friends** and choose
   **Invite to Party**.

![Friends in the same party](docs/images/ingame-friends-party.jpg)

The full guide with screenshots and troubleshooting is in
[docs/friends.md](docs/friends.md).

---

## Hosting a Dedicated Server

### Requirements

- ✅
  [Visual C++ 2015-2022 Redistributable](https://aka.ms/vs/17/release/vc_redist.x64.exe)
- ✅ Text editor ([VS Code](https://code.visualstudio.com/),
  [Notepad++](https://notepad-plus-plus.org/), or
  [Sublime Text](https://www.sublimetext.com/))
- ✅ Computer or VPS with 24/7 uptime
- ✅ Decent internet connection (10+ Mbps upload recommended)
- ✅ Basic technical knowledge
- ⚠️ Port forwarding access (or see
  [alternatives](#port-forwarding-alternatives))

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

2. **Add BOIII files** to your server directory

3. **Configure server settings:**

   - Edit `zone/dedicated.cfg`
   - Set server name, map rotation, game mode
   - Configure player count and rules

4. **Setup firewall rules:**

   - Allow UDP port 27017 (or your custom port)
   - Allow TCP port 27017 (optional but recommended)

5. **Launch server:**

   ```bash
   boiii.exe -dedicated
   ```

6. **Monitor** the console for any errors

   When `fs_game` is set to a Workshop mod ID (for example
   `+set fs_game 2631943123`), the server checks the Steam Workshop on startup
   and updates the mod in `mods/` if a newer version is out. Add
   `-no-mod-update` to turn this off.

### Connection

**Option 1: Server Browser**

- Open Ezz BOIII client
- Navigate to "Server Browser"
- Find your server and join!

**Option 2: Direct Connect**

- Open console (press `~`)
- Type: `/connect IP:PORT`

**Examples:**

- Local: `/connect 192.168.1.100:27017`
- WAN: `/connect 45.123.67.89:27017`

> [!TIP]
>
> Find your local IP: Press `Win + R`, type `cmd`, then type `ipconfig`
>
> Find your WAN IP: Visit [WhatIsMyIP.com](https://www.whatismyip.com/)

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

Want to build Ezz BOIII yourself? Here's how! 🔨

### Prerequisites

- [Git](https://git-scm.com/downloads)
- [Visual Studio 2022 or newer](https://visualstudio.microsoft.com/downloads/)
  (Community is free) with the **Desktop development with C++** workload
- For the MSBuild option only: the **C++ Clang tools for Windows** component in
  Visual Studio. The build script offers to add it.

Everything else (LLVM 23, Premake and Ninja) is downloaded automatically into
`.tools/` the first time you build, unless a suitable version is already
installed.

### Build Steps

![build.bat menu](docs/images/builder.png)

1. **Clone the repository:**

   ```bash
   git clone --recursive https://github.com/Ezz-lol/boiii-free.git
   cd boiii-free
   ```

   Download it with git, not as a ZIP. The ZIP does not include the
   dependencies.

2. **Run `build.bat`** (double-click it or run it from a terminal) and pick an
   option:

   | Option                          | What it does                                |
   | ------------------------------- | ------------------------------------------- |
   | Build Release                   | Builds `boiii.exe` with Ninja (recommended) |
   | Build Debug                     | Same, with a debug build                    |
   | Build Release (msbuild)         | Builds through the Visual Studio solution   |
   | Build Debug (msbuild)           | Same, with a debug build                    |
   | Generate Visual Studio solution | Creates `build/boiii.sln` to open in VS     |
   | Update submodules only          | Re-downloads missing or broken dependencies |
   | Clean build output              | Deletes the `build/` folder                 |

   Every build option fetches all submodules first, so a clone made without
   `--recursive` works too.

   From a terminal you can skip the menu: `build.bat release`, `debug`,
   `msbuild`, `msbuild-debug`, `vs`, `deps` or `clean`.

3. **Find your build** in `build/bin/x64/Release/boiii.exe`.

On Linux, `./build.sh` shows the same kind of menu and cross-compiles inside the
Docker image (needs docker or nerdctl). On Windows, `build.sh` opens the same
menu as `build.bat`.

---

## GSC Scripting Additions

This project supports loading raw GSC code with a more relaxed syntax and adds
extra utility functions to make scripting and mod development easier.

For the full guide and examples, see
[docs/gsc-scripting.md](docs/gsc-scripting.md).

---

## Credits

**BOIII Development Team** 💪

- Developers, contributors, and the entire BOIII community

**Special Thanks:**

- [Likeicareaboutit](https://github.com/Likeicareaboutit) - Steam Workshop
  Downloader
- [framilano](https://github.com/framilano) - BO3 Server Installer
- Everyone in the [BOIII Discord](https://dc.ezz.lol) community! 😎

---

## Disclaimer

This software has been created purely for the purposes of academic research and
to preserve access to Call of Duty: Black Ops III multiplayer and zombies modes.
It is not intended to be used to harm others or violate any terms of service.

**Project maintainers are not responsible or liable for misuse of the software.
Use responsibly.**

This is a non-profit, community-driven project, made to be used with your own
copy of the game.

---

<p align="center">
  <strong>Join our community!</strong><br>
  <a href="https://dc.ezz.lol">Discord</a> • 
  <a href="https://github.com/Ezz-lol/boiii-free">GitHub</a> • 
  <a href="https://github.com/Ezz-lol/boiii-free/issues">Report Issues</a> •
  <a href="https://forum.ezz.lol/topic/5/bo3-guide">Installation Guide</a>
</p>

<p align="center">
  Made with ❤️ by the BOIII community ☄️
</p>
