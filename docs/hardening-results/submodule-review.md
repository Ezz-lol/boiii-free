# Submodule review

Reviewed 2026-12-27, for
[review-submodules](../hardening-tasks/review-submodules.md).

## Verdict

**I found no evidence of tampering in any of the 26 submodules.** That is a
limited statement: only discord-rpc's changes and most of hksc were read line by
line. For the rest I checked where the code comes from, scanned it for
suspicious calls, and looked up known vulnerabilities.

- **xz is not a backdoored version.** The pin is 25 commits after 5.8.4, and the
  backdoor files are gone.
- **All 26 are at their pinned commits,** and every commit is on a branch of the
  repository that `.gitmodules` names.
- **Three sources are not the original project:** discord-rpc (a fork), sqlite
  (an unofficial mirror) and SteamworkSDK (an unofficial mirror).
- **Four pins have published vulnerabilities in code this project compiles:**
  curl, zstd, stb and rapidjson. The other hardening tasks remove every use of
  curl and zstd. stb needs a change here. rapidjson appears to have no fix to
  move to yet. gtl also has a bug without a CVE, fixed after the pin.
- **opus matters most of what stays,** because it decodes voice data sent by
  other players. Its own hardening checks are switched off by a mistake in
  `deps/premake/opus.lua`.

Nothing from the submodules was compiled or run.

## All 26 submodules

"Behind" counts commits on the live default branch after the pin. "Depth" is how
closely the code was read:

- **A**: read line by line, with the gaps listed in the details below
- **B**: history, build files and selected code read
- **C**: source, version, file listing, suspicious-call scan and vulnerability
  search only. The code itself was not reviewed.

| Submodule        | Pin        | Version             | Source                | Behind         | Known flaws at this pin                                                              | Depth | After hardening |
| ---------------- | ---------- | ------------------- | --------------------- | -------------- | ------------------------------------------------------------------------------------ | ----- | --------------- |
| argparse         | `7d093f8e` | 3.2 + 24            | Official              | 0              | None found                                                                           | C     | Keep            |
| asmjit           | `0464e1c8` | No tags, 2026-10-16 | Official              | 9              | None found. Later bug fixes in the memory allocator                                  | C     | Keep            |
| brotli           | `d89c4b1c` | 1.2.0 + 195         | Official              | 36             | None found. The fix for CVE-2026-111497 is included                                  | C     | Remove          |
| concurrentqueue  | `36c5755d` | 1.0.5 + 12          | Official              | 3              | None found                                                                           | C     | Keep            |
| curl             | `d755a5f7` | 8.4.0               | Official              | Latest: 8.24.0 | 60 published, most not reachable here. See below                                     | B     | Remove          |
| discord-rpc      | `382148c6` | 3.4.0 + 14          | **Third-party fork**  | Not counted    | None found. The original stopped in 2020                                             | A     | Remove          |
| frozen           | `6791f856` | 1.2.0 + 22          | Official              | 0              | None found                                                                           | C     | Keep            |
| gsl-lite         | `b19adc1f` | 1.1.1               | Official              | 0              | None found                                                                           | C     | Keep            |
| gtl              | `b9a2586e` | 1.3.1               | Official              | 25             | Out-of-bounds write in small tables, fixed later in `f3bf6ef`                        | C     | Keep            |
| hksc             | `afa5ace6` | dec-11feb24 + 140   | Official, one author  | 2              | None found                                                                           | A     | Keep            |
| imgui            | `c9a52f48` | 1.93.0 + 57         | Official              | 114            | None found                                                                           | C     | Likely remove   |
| libtomcrypt      | `6c6d5104` | 1.18.2 + 1245       | Official              | 94             | Later security fixes. The two worst are in features not used here                    | C     | Keep            |
| libtommath       | `ae40a87a` | 1.3.0 + 418         | Official              | 28             | None found. The fix for CVE-2023-36328 is included                                   | C     | Keep            |
| minhook          | `8af6b4ac` | 1.3.4 + 17          | Official              | 8              | None found. Later crash fixes                                                        | C     | Keep            |
| opus             | `0145a624` | 1.6.1 + 101         | Official              | 38             | None found in opus itself                                                            | C     | Keep            |
| portaudio        | `1ca0eeed` | 19.7.0-RC2 + 265    | Official              | 9              | None found                                                                           | C     | Keep            |
| rapidjson        | `297637bc` | 1.1.0 + 764         | Official              | 0              | CVE-2024-39684 appears unfixed upstream. CVE-2024-38517 is fixed                     | C     | Keep            |
| sqlite           | `9332f79c` | 3.54.1              | **Unofficial mirror** | 1              | CVE-2026-156335 and some FTS5 ones, in features this build leaves off                | C     | Keep            |
| sqlite_orm       | `69917bd0` | 1.9.1 + 1           | Official              | 1500           | None found                                                                           | C     | Keep            |
| stb              | `4e9b368b` | stb_image 2.30      | Official              | 344            | CVE-2026-5185, CVE-2026-5186 and CVE-2026-5313, all in the GIF reader                | C     | Keep            |
| stb_image_resize | `703100c5` | No tags, 2026-11-01 | Official              | 3              | None found                                                                           | C     | Remove          |
| SteamworkSDK     | `20509c3c` | 1.37 (2016)         | **Unofficial mirror** | 32             | None found. Only headers are used                                                    | C     | Keep            |
| udis86           | `56ff6c87` | 1.7.2 + 84 (2014)   | Official, abandoned   | 0              | None found                                                                           | C     | Keep            |
| xz               | `941bde61` | 5.8.4 + 25          | Official              | 65             | Three later advisories, all in encoder or filter code not compiled here              | B     | Remove          |
| zlib             | `99623ef7` | 1.4                 | Official              | 55             | None found                                                                           | C     | Keep            |
| zstd             | `3b8634e0` | 1.6.0 pre-release   | Official              | 334            | CVE-2026-124851 (information leak). The fix, `0c9d297`, came two weeks after the pin | C     | Remove          |

How to read this table:

- "None found" means one web search and a look at later commits turned up
  nothing. It is weak evidence.
- "Official" means the repository belongs to the project or its known author.
  This rests on the repository's name and history. Commit signatures were not
  verified.
- For curl, the pin was matched to the `curl-8_4_0` tag and the fetched
  branches, not to the live branch tip.

### Nested submodules

Only rapidjson has one: `thirdparty/gtest`. The build doesn't use it, and it was
not fetched. Keep `--recursive` out of the build workflow.

### Committed binaries and large files

None of these are compiled or linked by the premake files. This list comes from
file types and extensions, and the files were not analysed.

- **discord-rpc:** `lib/libdiscord-rpc.a`, 812 KB, built by the fork's author
- **SteamworkSDK:** many Valve programs and libraries, such as
  `client/steam.exe`
- **imgui:** two `glfw3.lib` files and fonts, for its examples
- **stb:** `tests/oversample/oversample.exe`, 54 KB
- **brotli, zstd, opus, xz:** compressed test data and training data
- **sqlite:** `sqlite3.c` is 9.6 MB, which is normal for its single-file form

The one prebuilt library that is linked, `WebView2LoaderStatic.lib`, is not a
submodule. See
[verify-webview2-library](../hardening-tasks/verify-webview2-library.md).

## xz

- **Version:** 25 commits after 5.8.4, and included in 5.8.5. The backdoored
  releases were 5.6.0 and 5.6.1 (CVE-2024-3094).
- **Backdoor files:** `m4/build-to-host.m4` and the two payload test files are
  absent. The history shows the maintainer, Lasse Collin, removing the payloads
  on 2024-04-09 in `e93e13c8`.
- **The attack route doesn't apply:** it needed xz's own build scripts. This
  project compiles 32 `.c` files directly through premake.
- **The attacker's other commits are still in the history.** "Jia Tan" authored
  450 commits up to this pin, and 96 touch files compiled here, including 419
  current lines of `lzma_decoder.c`. I listed those commits but did not audit
  the lines. My recollection that the maintainer re-reviewed them is
  unconfirmed.
- **Use:** only the Workshop downloader, `workshop/steam_cdn.cpp`.

## discord-rpc

- Discord's original `master` (`963aa9f3`) is an ancestor of the pin. The fork
  adds four commits, and I read the whole difference.
- **Code changes:** four new fields for two buttons in `discord_rpc.h`, and 21
  lines in `serialization.cpp` that write them out. Nothing malicious.
- **Other changes:** README edits and the prebuilt library listed above, which
  this project doesn't link.
- **Use:** only `src/client/component/discord.cpp`.

## hksc

hksc is a Lua 5.1 compiler changed to produce Havok Script. It has one author
and 859 commits since 2022. The build compiles about 19,500 lines, of which
8,279 (`ldecomp.c`) are switched off by `deps/hksc-config/hkscconf.h`.

- **Read in full or nearly so:** `hksclib`, `ldo`, `lstate`, `lapi`, `lzio`,
  `lmem`, `llex`, `ldump`, `lobject`, `lstring`, `lprintf` and `lgc`.
- **Read as differences from Lua 5.1.1:** `lparser` and `lcode`, except the ends
  of both.
- **Only scanned:** `lundump`, `ltable`, `lstruct`, `ldebug`, `lprint`, `lcmp`,
  `lfunc`, `ldecomp`, `ltests`, `lbitmap` and `llist`.
- **Scan results:** no networking, process launching, registry or library
  loading in compiled code. No encoded blobs or hidden characters.
- **How it is used:** `script.cpp` compiles Lua source text only, and hksc
  rejects bytecode in that mode. Precompiled Lua files skip hksc and go straight
  to the game, so this review says nothing about them.
- **Minor weaknesses:** an unprotected internal error calls `exit()`, and
  constant folding has undefined behaviour for very large numbers.

## curl

The list comes from the curl project's own vulnerability data (`docs/vuln.pm` in
`curl/curl-www` at `7e3285a`). It has 60 published vulnerabilities that affect
8.4.0: 14 medium, 46 low, none high or critical.

This build uses Windows' own TLS (Schannel) and has no HTTP/2, HTTP/3 or SSH.
FTP, SMB, TFTP, LDAP, mail and several other protocols are off. The project sets
only basic options: no cookies, HSTS, netrc, proxy, login or client
certificates.

**Exposure as used: none confirmed.** I judged this from each entry's title,
affected area and the options set in `src/`, not by testing.

- **CVE-2024-7264** is the closest match, because it affects Schannel builds. It
  needs the certificate-information option, which this project never sets.
- **Proxy password leaks** could matter only if the PC has proxy settings with a
  password in its environment variables. That curl reads those by default is
  from memory, unconfirmed.

| Area                                 | CVEs                                                                                                                                                                                             | Why not exposed                            |
| ------------------------------------ | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------ | ------------------------------------------ |
| Other TLS libraries                  | 2026-115528, 2026-107928, 2026-87866, 2026-80230, 2025-14819, 2024-8096                                                                                                                          | Schannel is used instead                   |
| Schannel, certificates and TLS reuse | 2026-124332, 2026-80231, 2026-8932, 2024-7264                                                                                                                                                    | The options involved are never set         |
| SSH, SCP and SFTP                    | 2026-124334, 2026-111482, 2026-87865, 2026-9547, 2025-15224, 2025-15079, 2025-10966                                                                                                              | Not built                                  |
| HTTP/2                               | 2026-18924, 2026-10536, 2024-2398                                                                                                                                                                | Not built                                  |
| FTP, TFTP, SMB, LDAP and mail        | 2026-92389, 2026-92388, 2026-87864, 2026-13608, 2026-8286, 2026-5773, 2026-4873, 2025-14017                                                                                                      | Switched off                               |
| Command-line tool                    | 2026-111951, 2026-92390, 2026-86410, 2026-12064                                                                                                                                                  | Tool not built                             |
| Cookies and HSTS                     | 2026-87863, 2026-82209, 2026-8924, 2026-6276, 2024-9681, 2023-46219, 2023-46218                                                                                                                  | Never enabled                              |
| Logins, tokens, netrc and proxies    | 2026-94266, 2026-86414, 2026-86409, 2026-19931, 2026-11856, 2026-8927, 2026-8458, 2026-7168, 2026-6429, 2026-6253, 2026-5545, 2026-3784, 2026-3783, 2026-1965, 2025-14524, 2025-0167, 2024-11053 | Never enabled, except as noted above       |
| Other                                | 2026-125700, 2026-92391, 2025-0725, 2024-2004                                                                                                                                                    | MIME, old zlib or protocol lists; not used |

A separate weakness is in this project, not curl: `src/` lets curl follow
redirects without limiting protocols, so an HTTPS download could be redirected
to plain HTTP.

## Other findings

- **stb:** three published flaws are in the GIF reader, which
  `src/common/utils/image.cpp` enables. GIFs are only needed for Workshop
  previews. Later commits rework that reader, but they don't name the CVEs, so I
  can't confirm they fix all three.
- **opus:** `opus.lua` passes `OPUS_FORTIFY_SOURCE=ON` and similar CMake
  settings as macros, which do nothing. The macro that turns on opus's runtime
  checks, `ENABLE_HARDENING`, is on by default in opus's own CMake build but is
  missing here. The version text also says 1.5.2 instead of 1.6.1.
- **curl.lua** has the same mistake with some of its CMake settings. The
  protocol switches do work.
- **gtl:** the out-of-bounds write was found through a table-loading function. I
  did not confirm whether this project's normal inserts and erases can reach it.
- **sqlite:** I couldn't compare the mirror with sqlite.org, because this
  environment's network blocks that site. The project only opens its own local
  database. CVE-2026-156332 turned up in the search but was not examined.
- **rapidjson:** the CVE-2024-39684 status rests on Debian's tracker and a look
  at the number-parsing code.
- **libtomcrypt:** the fixes for `ecc_recover_key` and RFC 6979 signing are in
  options this project leaves off. A later timing-leak fix is in ECC code it
  does use.
- **portaudio** loads `dsound.dll`, `avrt.dll` and `ksuser.dll` by bare name.
  That is relevant to
  [lock-down-dlls-and-lua](../hardening-tasks/lock-down-dlls-and-lua.md).
- **Warnings are off** for every dependency in `deps/premake/*.lua`.

### Third-party code outside the submodules

- `src/common/utils/HTTPRequest.hpp`: a second HTTP client, unencrypted, that
  Lua scripts reach through `lua/axios.cpp`. Removing curl alone doesn't close
  this. Not reviewed.
- `src/client/launcher/xxhash.h`: used only by the old launcher. Not reviewed.
- `deps/extra/udis86/libudis86/itab.c` and `itab.h`: generated instruction
  tables. They look like plain data, but I didn't regenerate them to compare,
  because that means running an upstream script.

## Recommendations, most important first

1. **Remove what the other tasks make unused:** curl, brotli, zstd, xz,
   discord-rpc and stb_image_resize, plus WebView2, `HTTPRequest.hpp` and
   `xxhash.h`. Remove imgui too if the download overlay goes. For each, delete
   the submodule, its `.gitmodules` entry and its premake file. Search `src/`
   again first, since this list predicts the other tasks' results.
2. **stb:** delete `STBI_ONLY_GIF` once Workshop previews are gone, and update
   the pin.
3. **opus:** add `ENABLE_HARDENING` to `opus.lua`, fix the version text, and
   keep this pin current.
4. **Update gtl, minhook and libtomcrypt** for the fixes listed above, then
   asmjit and libtommath.
5. **sqlite:** move to 3.55.0, and compare `sqlite3.c` with the official
   download by hand.
6. **If curl has to stay,** update it to 8.24.0 and limit downloads and
   redirects to HTTPS. If zstd stays, update it to 1.6.0.
7. **Watch rapidjson** for a CVE-2024-39684 fix, and consider replacing udis86,
   which has had no updates since 2014.
8. **Leave SteamworkSDK where it is.** The old version is deliberate, and only
   its headers are used.

No pins were changed. Review the difference before accepting any update.

## What was not checked

- Whether anything compiles or works in the game
- The code of the 22 submodules marked C
- Commit signatures, or the contents of committed binaries
- The mirrors of sqlite and SteamworkSDK against the official downloads
