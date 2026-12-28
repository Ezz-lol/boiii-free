# Optional hardening tasks

Each file here is one optional task. All but
[add-lan-discovery](add-lan-discovery.md) come from the security audit of commit
`4e60eb524b71535b274aa28dc67358e4ff76dcd2`. Pick any, skip any, and do them in
any order. The only hard ordering limit is the one marked as blocking below.

To start one, open a new session and say: "Do the task in
`docs/hardening-tasks/<file>.md`".

## Status

Every task except the last is done in the code. The task files stay as they
were, as a record of why each change was made, so the problems and line numbers
in them describe the code before the changes.

- **Not done:** [test-in-isolated-vm](test-in-isolated-vm.md). It needs your own
  PC and copy of the game. Follow the
  [checklist](../hardening-results/vm-test-checklist.md). Until it passes, treat
  the build as untested.
- **Not needed:** [verify-webview2-library](verify-webview2-library.md). The new
  launcher doesn't use that library, so it was deleted.
- **Results of the reviews:**
  [upstream comparison](../hardening-results/upstream-comparison.md) and
  [submodule review](../hardening-results/submodule-review.md).

## Goal

A fully working **offline LAN** multiplayer game: the PCs need no internet, only
a local network. The network is not air gapped. No task should break this.

## Recommended order

Security comes first: build inputs are checked before anything is built, and the
Critical findings come before the rest. After each task that edits C++, compile
and check that hosting and joining still work before starting the next.

| Step | Task                                                            | Why here                                                                            |
| ---- | --------------------------------------------------------------- | ----------------------------------------------------------------------------------- |
| 1    | [compare-with-upstream](compare-with-upstream.md)               | Establishes a trusted baseline before any file changes.                             |
| 2    | [review-submodules](review-submodules.md)                       | Unblocks compiling, and checks the code that goes into the exe.                     |
| 3    | [harden-build](harden-build.md)                                 | Pins and checksums the build tools before anything is built.                        |
| 4    | [remove-updater](remove-updater.md)                             | Critical. Stops your build being replaced by upstream's.                            |
| 5    | [replace-launcher](replace-launcher.md)                         | Critical. Settles whether WebView2 stays, and removes the launcher's download code. |
| 6    | [verify-webview2-library](verify-webview2-library.md)           | Only needed if step 5 kept WebView2. Otherwise skip it.                             |
| 7    | [remove-content-downloads](remove-content-downloads.md)         | Critical. Simpler once the launcher's Workshop tab is gone.                         |
| 8    | [lock-down-dlls-and-lua](lock-down-dlls-and-lua.md)             | Critical. Adds per-mod trust, after downloads are gone.                             |
| 9    | [remove-internet-features](remove-internet-features.md)         | Removes outbound internet traffic.                                                  |
| 10   | [limit-to-lan](limit-to-lan.md)                                 | Filters traffic once the internet features are gone.                                |
| 11   | [fix-parser-and-temp-dll-bugs](fix-parser-and-temp-dll-bugs.md) | Medium severity fixes.                                                              |
| 12   | [add-lan-discovery](add-lan-discovery.md)                       | New feature, built on the LAN-only filter.                                          |
| 13   | [test-in-isolated-vm](test-in-isolated-vm.md)                   | Checks the finished result, including offline LAN play.                             |

## Blocking

"Blocking" means another task here cannot be carried out until this one is done.
It says nothing about whether you should do it.

- [review-submodules](review-submodules.md) blocks
  [test-in-isolated-vm](test-in-isolated-vm.md). The dependency folders are
  empty, so nothing compiles until they are filled.
- It also blocks the compile check at the end of the tasks that edit C++. The
  edits themselves can be done without it.

No other task blocks another.

## Tasks

"Severity" is the highest audit rating among the findings a task covers. A dash
means the task is a check, not a fix.

| Task                                                            | What it does                                 | Severity | Blocking | Blocked by                                |
| --------------------------------------------------------------- | -------------------------------------------- | -------- | -------- | ----------------------------------------- |
| [compare-with-upstream](compare-with-upstream.md)               | Check this copy matches the original project | -        | No       | Nothing                                   |
| [review-submodules](review-submodules.md)                       | Fetch and review the 26 dependencies         | -        | **Yes**  | Nothing                                   |
| [verify-webview2-library](verify-webview2-library.md)           | Check the one precompiled library            | High     | No       | Nothing                                   |
| [remove-updater](remove-updater.md)                             | Remove the updater and exe downloads         | Critical | No       | Nothing                                   |
| [replace-launcher](replace-launcher.md)                         | Swap the web launcher for a minimal one      | Critical | No       | Nothing                                   |
| [remove-content-downloads](remove-content-downloads.md)         | Remove FastDL, Workshop and SteamCMD         | Critical | No       | Nothing                                   |
| [lock-down-dlls-and-lua](lock-down-dlls-and-lua.md)             | Block plugin DLLs and untrusted unsafe Lua   | Critical | No       | Nothing                                   |
| [remove-internet-features](remove-internet-features.md)         | Remove master servers, UPnP and Discord      | High     | No       | Nothing                                   |
| [limit-to-lan](limit-to-lan.md)                                 | Accept only LAN traffic, fix RCON            | High     | No       | Nothing                                   |
| [fix-parser-and-temp-dll-bugs](fix-parser-and-temp-dll-bugs.md) | Fix three specific bugs                      | Medium   | No       | Nothing                                   |
| [harden-build](harden-build.md)                                 | Pin and checksum build inputs                | High     | No       | Nothing                                   |
| [add-lan-discovery](add-lan-discovery.md)                       | Find LAN hosts without typing an IP          | -        | No       | Nothing                                   |
| [test-in-isolated-vm](test-in-isolated-vm.md)                   | Build, run and capture traffic in a VM       | -        | No       | [review-submodules](review-submodules.md) |

## Tasks that touch the same code

These work in either order. Each file says what to do differently if the other
task is already done.

- [remove-updater](remove-updater.md) and
  [replace-launcher](replace-launcher.md): startup looks for the launcher's
  `main.html`, and both cover the launcher's version download.
- [remove-updater](remove-updater.md) and
  [remove-content-downloads](remove-content-downloads.md): FastDL uses two small
  updater headers.
- [replace-launcher](replace-launcher.md) and
  [remove-content-downloads](remove-content-downloads.md): the launcher's
  Workshop tab calls the download code.
- [replace-launcher](replace-launcher.md) and
  [verify-webview2-library](verify-webview2-library.md): dropping WebView2 makes
  the library check unnecessary.

## Offline LAN decisions

- **Map sharing:** all downloading goes, including FastDL. Copy files by hand.
- **Friends list:** removed. Open party and join by IP stay.
- **Finding games:** a LAN discovery task was added.
- **Mods:** blocked from unsafe Lua unless listed in a trust file.

## Before pushing or tagging

- This GitHub fork is public, so anything pushed here can be read by anyone.
- No workflow publishes anything, and pushing a tag starts nothing.
