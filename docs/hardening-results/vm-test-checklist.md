# Checklist for the VM test

This is [test-in-isolated-vm](../hardening-tasks/test-in-isolated-vm.md),
adapted to what the hardening changed. All of that code was checked by reading
it, by compiling and linking it for Windows, and by small tests where the game
isn't needed. **None of it has run in the game yet**, so expect to find
mistakes, and don't use a build outside a VM before parts 1 to 3 pass.

Stop at the first failed step in part 2, and write down the message. Later steps
mean little if the game doesn't start.

## 1. Prepare

- [ ] Get a build as described in [building.md](../building.md), and check its
      hashes. Write down the commit from `BUILD-INFO.txt`.
- [ ] Create two Windows VMs, A and B, without shared folders, a shared
      clipboard or personal files. Both need Steam and the game.
- [ ] Install the build and its `data` folder on both, as described in
      [installing-data.md](../installing-data.md). Every PC needs the same
      build: the messages between them changed, so older builds can't join.
- [ ] Set Steam to offline mode, then connect both VMs to a private virtual
      network with no internet.
- [ ] Take a snapshot of both.
- [ ] Record the traffic with Wireshark outside the VMs, and the activity of
      `boiii.exe` with Process Monitor inside A.

## 2. Does it start

These parts depend on addresses inside the game's exe, where a mistake usually
means a crash at startup.

- [ ] The launcher window opens. Its text and buttons fit at 100% and 150%
      display scaling, also after dragging it to a monitor with another scaling.
- [ ] The player name, launch options, color and screen effects are still there
      after closing and reopening it. The name and options are saved by
      **Launch**, the other two as soon as they change.
- [ ] The list of installed mods and maps shows what is on the disk, including
      an item subscribed to in Steam.
- [ ] The maps of the game and the installed DLC are in that list too, with the
      right titles, and maps of DLC that isn't installed are not. **ADDED ONLY**
      hides them, also together with MAPS or MODS.
- [ ] Using only the keyboard, Tab and the arrow keys reach every control and it
      is always clear which one is selected. Space switches an option on or off,
      and the line at the bottom explains it. Enter launches and Esc exits.
- [ ] A map whose title in `workshop.json` is `%s%n ## ###x` shows exactly that
      text.
- [ ] An item without a file in `%LOCALAPPDATA%\boiii\cache\mod_previews` shows
      `[ NO SIGNAL ]`. After the game has reached its main menu once, its
      picture is there.
- [ ] With the launcher closed, replace cached previews with a text file, a
      cut-off PNG, a PNG of 4000x4000 pixels, a file over 4 MiB, and a link to a
      good PNG made with `mklink`. Each shows `[ NO SIGNAL ]` and the launcher
      keeps working.
- [ ] **Launch** starts the game and it reaches the main menu. If it doesn't,
      suspect the hooks in `patch_unsafe_lua_functions` first, above all the two
      `require` loaders. Their addresses are not verified.
- [ ] With another version of the game's exe, it stops with a message about
      verifying the game files. Use a copy of the game folder for this.
- [ ] After starting the game from the launcher without changing an option, a
      question in the game's overlay still appears and its buttons work, for
      example the one in part 4 before B follows A. The launcher and the overlay
      use the same drawing library in one process.
- [ ] The Social, Mods, Workshop and server browser menus open without a Lua
      error.
- [ ] With **No console window**, **Developer console**, **Full console log**
      and **Allow cheats** all off, the `~` key does nothing in the menu and in
      a match, also with a mod loaded and with another keyboard layout. The
      console window shows messages but takes no text.
- [ ] In that same match, `god`, `noclip`, `give all`, `g_speed 500` and
      `player_sustainAmmo 1` can't be used. To try them, start once with only
      **Developer console** on: each is refused.
- [ ] Turn on **Allow Cheats** in the game's settings and restart the game from
      the launcher with it off. It is off again.
- [ ] With **Developer console** on, `~` opens the console and the console
      window takes commands. With **Allow cheats** on, `god` works. Turning it
      off during a match puts speed, gravity and ammo back to normal.

## 3. Does it stay on the local network

- [ ] Stay in the menu for 10 minutes, then exit. Wireshark shows no packet from
      `boiii.exe` to an address outside the private network.
- [ ] There is no DNS request for `ezz.lol`, `demonware.net`, `github.com`,
      `archive.org` or a Steam Workshop address. The console may say that a
      lookup was refused. That is the block working.
- [ ] Process Monitor shows writes only in the game folder,
      `%LOCALAPPDATA%\boiii` and the temp folder, and no new program started.
- [ ] Give VM A internet access and repeat the first two checks. This matters
      most: only now would forgotten code get an answer. Take the access away
      again afterwards.

## 4. Playing together

- [ ] Multiplayer: A hosts a match and B joins by IP address. Play for 10
      minutes.
- [ ] The same in Zombies and in campaign co-op.
- [ ] Voice chat works in both directions.
- [ ] With the party closed, B can't join the party. After `party_open`, it can.
- [ ] A joins a server while B is in its party. B is asked before it follows,
      and stays where it is after **No**.
- [ ] Change the map while B is connected. B stays in the game.
- [ ] A removes B with **Kick players**. B can't remove A.
- [ ] Set `net_password` on A. B can join only with the same password. Search
      the Wireshark capture for the password: it must not be in there.
- [ ] B finds A in the server browser without typing an address, also when it is
      opened from the Play Local menu. After A sets **Visible on Local Network**
      (`sv_lanDiscoverable`) to disabled, B no longer finds it, but can still
      join by IP address.
- [ ] Repeat the first test with [the firewall rules](../firewall.md) in place.

## 5. Maps and mods

- [ ] A custom map that both have, one from `usermaps` and one from Steam's
      folder, loads for both.
- [ ] B lacks the map. B gets a message that names it, and nothing is
      downloaded.
- [ ] B has another version of the map. B gets a message about the versions.
- [ ] An untrusted mod loads. If it uses files or DLLs, the console says that
      they are blocked.
- [ ] After following [trusting-mods.md](../trusting-mods.md), the same mod can
      use them.
- [ ] Change one byte in one of its files. The mod is untrusted again.
- [ ] Load a trusted mod that uses its powers, then an untrusted one. The second
      is refused until the game restarts.
- [ ] Note every `Blocked a script's console command` line in the console, with
      the map it came from. These show whether the short list of allowed
      commands breaks a map you care about.

## 6. Finish

- [ ] Write down what failed, with the commit and the console output.
- [ ] Go back to the snapshots.

A pass describes this one build. Repeat parts 2 and 3 after every change to the
code.
