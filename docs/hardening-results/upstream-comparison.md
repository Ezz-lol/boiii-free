# Upstream comparison result

**Verdict: matches upstream.** The audited code is byte-for-byte the code
`Ezz-lol/boiii-free` published as version `v3.1.0`. This fork has only added
documentation since then, so there were no code differences to review.

Checked on 2026-12-27 (UTC). Upstream was downloaded as data only. Nothing from
it was checked out, built or run, and its submodules were not downloaded.

## What was checked

| Question                                 | Answer                                                                                               |
| ---------------------------------------- | ---------------------------------------------------------------------------------------------------- |
| Is the audited commit in upstream?       | Yes. `4e60eb524b71535b274aa28dc67358e4ff76dcd2` ("Formatting", XFrozedyX, 2026-11-18)                |
| Where?                                   | It is the newest commit on upstream's `main` branch and is tagged `v3.1.0`. `beta` also contains it. |
| What has this fork added, to `d996f44`?  | Two commits: `86d0568` and its merge `d996f44`                                                       |
| What do they change?                     | 14 new files in `docs/hardening-tasks/` and 9 lines in `README.md`. No code, scripts or settings.    |
| Is the local copy of the history intact? | Yes. `git fsck` reported no damaged or missing objects. A "dangling" line is harmless.               |

A commit hash is calculated from every file in the commit and all history before
it. The same hash therefore means the same content, including the exact version
of each of the 26 submodules.

This proves the copy is faithful. It does not prove that upstream's code is
safe, and it says nothing about the contents of the submodules or the bundled
binary files. Those have separate tasks:
[Review submodules](../hardening-tasks/review-submodules.md) and
[Verify the WebView2 library](../hardening-tasks/verify-webview2-library.md).

## The two oddities

### `steacmd.exe`

| Commit                                     | Author      | Date       | Message                                   |
| ------------------------------------------ | ----------- | ---------- | ----------------------------------------- |
| `1936537e43fb3ea013d12c4408afc6776d98a3c0` | Adam Killam | 2026-10-21 | Cleanup auto types in workshop components |

This looks like a typing mistake, not something planted. The commit rewrote a
correct line by hand:

```diff
-        "\"" + (dir_ / "steamcmd.exe").string() + "\" " + args;
+        std::format("\"{}/steacmd.exe\" {}", dir_.string(), args);
```

The same file still uses the correct name, `steamcmd.exe`, where it looks for
the program (line 273). From reading the code, the mistake should stop Workshop
downloads through SteamCMD from starting on Windows. It would also run any file
named `steacmd.exe` that something else had put in that folder. Upstream's
`beta` branch still has the mistake. Removing the content downloads removes this
code.

### Bundled files

| File or folder                                   | Commit                                     | Author      | Date       | What happened                                      |
| ------------------------------------------------ | ------------------------------------------ | ----------- | ---------- | -------------------------------------------------- |
| `deps/Microsoft.Web.WebView2`                    | `451303f63ece7e5d0b6fc82e79493c0c3618709d` | Adam Killam | 2026-07-23 | Added the licence and notice files                 |
| `deps/Microsoft.Web.WebView2`                    | `ca5ca4a863a3ef6c4ec1847b4150370a13fc3836` | Adam Killam | 2026-07-23 | Added the headers and `WebView2LoaderStatic.lib`   |
| `deps/Microsoft.Web.WebView2`                    | `097557badf7b5425d6117b4f29975023c538153e` | Adam Killam | 2026-09-17 | Replaced the library, stated version `1.0.4191.47` |
| `src/client/resources/dw/core_ffotd_tu32_593.ff` | `5cf36c050aabb887677984f5a7ef8c09e42fa004` | momo5502    | 2022-09-24 | Added in "Prepare more demonware support"          |

- The binary WebView2 library arrived in a commit titled "Resolve most premake
  lua warnings", which doesn't mention it. That is poor labelling, not proof of
  a problem. This check did not compare the library with Microsoft's original.
- The `.ff` file has not changed since 2022. It comes from the original project
  that upstream is based on. Its contents were not examined.

Author names are whatever the author typed into Git. The four Adam Killam
commits carry signatures, but they were not verified. The momo5502 commit has
none.

## Upstream changes after this version

On the day of the check, upstream's `beta` branch (`c9588493`) was 272 commits
ahead: 254 changes and 18 merges. None are in this fork. All 254 titles were
read, plus the code of the changes named below, except `4afeb605`, `e6122947`,
`412a461e` and `02a36ce5`, which are described from their titles and file lists.
This was not a full audit of `beta`, and nothing below was tested.

### Fixes worth considering

These still apply to an offline LAN game. Each needs its own review before being
copied.

| Commit     | Date       | Why it matters                                                                                                                                                                                                                                             |
| ---------- | ---------- | ---------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `38fd4207` | 2026-11-20 | **Look at this first.** According to this fix, the normal game (not the dedicated server) looks for each player's name, clan tag and player pointer 8 bytes away from the right place when hosting a match. The affected code both reads and writes there. |
| `e7744b92` | 2026-12-03 | Stops players other than the host from ending or restarting the match by sending a menu response.                                                                                                                                                          |
| `603fa9ce` | 2026-11-27 | Finds the "joining a lobby" data through the game's own reference instead of a fixed address, while handling messages from the host.                                                                                                                       |
| `a97dc394` | 2026-11-27 | Stops a loop that reads one entry past the end of a list when mods and maps load.                                                                                                                                                                          |
| `23d818e3` | 2026-11-19 | Moves clean-up of server queries to the main thread, which avoids two threads using the same data.                                                                                                                                                         |
| `ac40d233` | 2026-12-25 | Adds locks around menu scripts to fix a random crash.                                                                                                                                                                                                      |
| `7818e3c1` | 2026-12-25 | Fixes a server crash after scripts read missing array entries many times.                                                                                                                                                                                  |
| `88997db7` | 2026-12-12 | Stops an error in one console command or background task from crashing the game.                                                                                                                                                                           |
| `d1ca6ee4` | 2026-11-21 | Fixes text replacement that overwrites the start of the text. Here it can damage the first line of the asset limits file.                                                                                                                                  |

### Already covered by the hardening tasks

- `06785ce5` (2026-12-24) blocks remote admin (RCON) when no password is set.
  The audited version has no such check, which supports the audit's concern
  about empty passwords. `a791cb4d` adds a list of allowed addresses. Removing
  RCON covers both.
- `d1e0f396` (2026-11-21) and `4aea29a0` (2026-12-12) warn about unexpected DLLs
  in the game folder. They ask the player and can be told to ignore a file, so
  they are weaker than blocking.

### New features that add risk

Avoid these if you ever update from `beta`:

- `140a51f8` (2026-11-21) lets map and mod scripts make web requests and connect
  to databases. It is off by default for players but always on for dedicated
  servers.
- `4afeb605` and `e6122947` (2026-12-24) give scripts more power to call and
  replace the game's functions.
- `f15343df` (2026-12-24) can send the game log to other computers.
- `412a461e` (2026-12-05) adds friend requests and more online identity
  features.
- `f5a4e27a` (2026-11-19) lets a script ask three times, instead of once, to
  open a link you declined.
- `02a36ce5` (2026-12-01) adds a build script that downloads its own tools.

### Not fixed upstream

The three bugs in
[Fix parser and temp DLL bugs](../hardening-tasks/fix-parser-and-temp-dll-bugs.md)
have no fix on `beta`. The fragment and temporary DLL files have not changed
there, and no later change to the vote handling adds the missing limit.

## Repeat the check yourself

You need Git. Run this in an empty folder. It downloads history only and doesn't
run any of the project's code. In PowerShell, set the first line with
`$env:GIT_LFS_SKIP_SMUDGE = "1"` instead.

```sh
export GIT_LFS_SKIP_SMUDGE=1
git clone --bare --filter=blob:none https://github.com/Ezz-lol/boiii-free upstream.git
cd upstream.git
```

Find the audited commit. Upstream also has an old tag called `main`, so write
the branch name in full:

```sh
git rev-parse refs/heads/main
git branch --contains 4e60eb524b71535b274aa28dc67358e4ff76dcd2
git tag --points-at 4e60eb524b71535b274aa28dc67358e4ff76dcd2
```

When this was checked, the first command printed the audited hash. Upstream's
`main` will move on, but the second should still list `main`.

Trace the two oddities:

```sh
git log --no-renames --format="%H %as %an | %s" -S"steacmd" 4e60eb524b71535b274aa28dc67358e4ff76dcd2 -- src/client/component/steamcmd.cpp src/client/component/workshop/steamcmd.cpp
git show --no-renames 1936537e -- src/client/component/workshop/steamcmd.cpp
git log --no-renames --name-status --format="%H %as %an | %s" 4e60eb524b71535b274aa28dc67358e4ff76dcd2 -- deps/Microsoft.Web.WebView2
git log --no-renames --name-status --format="%H %as %an | %s" 4e60eb524b71535b274aa28dc67358e4ff76dcd2 -- src/client/resources/dw/core_ffotd_tu32_593.ff
```

List what upstream has done since:

```sh
git log --no-merges --format="%h %cs %an | %s" 4e60eb524b71535b274aa28dc67358e4ff76dcd2..c9588493
```

Then, inside your copy of this fork, see what it added:

```sh
git log --format="%H %cs %an | %s" 4e60eb524b71535b274aa28dc67358e4ff76dcd2..d996f44
git diff --name-status 4e60eb524b71535b274aa28dc67358e4ff76dcd2 d996f44
git fsck
```
