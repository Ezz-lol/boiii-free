# Project name and branding

The project is called **BOIII Free Audited**, or **BOIII** for short where space
is limited, such as the in-game watermark and console prefix. It is a fork of
Ezz BOIII: see [Origin and Attribution](../README.md#origin-and-attribution).

## Using the name

- Use the full name in window titles, file properties and headings.
- Use `BOIII` in running text and in the game.
- Mention Ezz BOIII only to credit it or to talk about upstream.
- Keep existing copyright and licence notices. The GPL requires it.

The icon, `src/client/resources/icon.ico`, is the letters "BFA" and was drawn
for this project. The splash image is the game's cover art, which belongs to
Activision and is not this project's branding.

## Old names that stay

| Name                                                | Where                            | Why it stays                                                                              |
| --------------------------------------------------- | -------------------------------- | ----------------------------------------------------------------------------------------- |
| `ezz-private*.key`, `ezz-public*.key`               | `src/client/component/auth.cpp`  | Key file names. A new name would leave the existing identity key unused.                  |
| `ezz-boiii-auth-v2`, `ezz-boiii-auth-alias-v2`      | `auth.cpp`                       | Input to key generation. A change would generate a different identity.                    |
| `ezz-boiii-auth-key-lock`                           | `auth.cpp`                       | Stops two copies writing the key at once. Old and new builds must use the same lock name. |
| `Engine.IsEZZBOIII`                                 | `component/lua/ui_scripting.cpp` | Lua mods may check it.                                                                    |
| `boiii.exe`, the `boiii` folders and `boiii_` dvars | Throughout                       | Renaming them would break installs, settings and trusted mods.                            |

Links and names in [docs/hardening-results](hardening-results) and
[docs/hardening-tasks](hardening-tasks) that point to upstream are records of
the audit and stay as written.

## Security notes on support

- The issue tracker is public. Crash dumps can hold the identity key, player
  name and file paths, so error messages and the bug report form say not to
  attach them.
- The program no longer points to the upstream Discord or forum, so this fork's
  users don't send their logs to a team that does not maintain this build.
