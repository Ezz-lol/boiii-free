# Sharing Maps and Mods

The game downloads no maps or mods, and a host can't send you any. When you join
a game whose map or mod you don't have, the game names it and stops. Get it in
one of these ways:

- **Subscribe in the Steam client.** Steam downloads it, and the game finds it
  in Steam's folder. Everyone who subscribes gets the current version.
- **Copy it from a friend**, for example with a USB drive or a shared folder.
  This guide shows how to check that nothing was changed or lost on the way.

> [!WARNING]
>
> **Refuse any map or mod with a `.dll` or `.exe` inside.** A map doesn't need
> one, and it can take over your PC. The script below looks for them. The only
> exception is a mod that you have decided to trust like a program: read
> [trusting-mods.md](trusting-mods.md) first.

## How the check works

A **hash** is a fingerprint of a file. If one byte changes, the hash is
completely different, and nobody can make another file with the same SHA-256
hash.

1. One person makes a list with the hash of every file.
2. Everyone else compares their copy with that list.
3. You compare the hash _of the list_ by talking to each other.

Don't skip step 3. The list usually travels with the files, so whoever changes
the files can also write a new list that matches them. They can't change what
your friend reads to you.

This shows that everyone has the same files. It doesn't show that the files are
safe, so the first copy should come from the author's own Steam Workshop page.

## Before you start

You need [Python](https://www.python.org/downloads/) 3.9 or newer and this
repository on each PC. Open a terminal in the repository.

The script only reads the folder. It never runs, changes or deletes anything in
it.

## One person: make the list

1. Find the folder of the map or mod. It is one of these:
   - `<game folder>\usermaps\<name>` for a map
   - `<game folder>\mods\<name>` for a mod
   - `<Steam library>\steamapps\workshop\content\311210\<number>` for an item
     you subscribed to in Steam

2. Make the list:

   ```
   python scripts/share_content.py create "C:\Games\BO3\usermaps\zm_example"
   ```

   This writes `zm_example.sha256` in the current folder. Use `--output` to
   choose another place. The list has to stay outside the folder of the map.

3. Write down the hash that the script prints. It is the hash of the list.

4. Give the others the folder and the list.

## Everyone else: check your copy

1. Copy the folder to your own PC first, and check that copy. Files on a USB
   drive or a shared folder can still change after the check.

2. Compare it with the list:

   ```
   python scripts/share_content.py verify "C:\Games\BO3\usermaps\zm_example" zm_example.sha256
   ```

3. Ask the person who made the list to **read its hash to you**, in person or in
   a call. Compare all of it, not just the start. A message is fine too, if it
   doesn't come the same way as the files: a note on the same USB drive proves
   nothing.

   You can also let the script compare it. It ignores spaces and capitals:

   ```
   python scripts/share_content.py verify "C:\Games\BO3\usermaps\zm_example" zm_example.sha256 --list-hash "1a2b3c4d ..."
   ```

4. Play only if the script says that all files match and the hash is the same.

## What the script reports

| Message                        | What to do                                                                 |
| :----------------------------- | :------------------------------------------------------------------------- |
| All files match the list       | Compare the hash of the list, then play.                                   |
| Missing, or Changed            | The copy is incomplete or another version. Copy it again.                  |
| Not in the list                | Someone added a file. Delete your copy and get a fresh one.                |
| Programs, DLLs or script files | Refuse the map or mod, unless you decided to trust it.                     |
| DIFFERENT LIST                 | Ask for the list again, and find out where the wrong one came from.        |
| error: ...                     | Nothing was checked. The message says why, for example a link in a folder. |

`--allow-programs` accepts a folder with programs inside. Everyone has to use it
for themselves, so nobody can decide it for you.

In your own scripts, use the exit code: `0` means all good, `1` means don't
play, and `2` means that nothing was checked.

## Where to put the files

```
Call of Duty Black Ops III/
  ├─ mods/<name>/zone/
  └─ usermaps/<name>/zone/
```

An item from Steam's folder has its files directly in the numbered folder. To
use a copy of it, put those files into `usermaps\<name>\zone`, or
`mods\<name>\zone` for a mod. Then check that `zone` folder, not the one around
it, because the list names the files as they were in Steam's folder.

Don't keep a copy of a map that you also subscribe to. If the versions differ,
you can't easily tell which one the game uses.

## What the game checks by itself

When you join, the game compares your map and mod with the host's:

- **Missing:** the message names the map or mod, with its Workshop ID if the
  host sent one.
- **Different:** the message says whether the host's version is newer or older,
  if the files show it.

This finds different versions, not tampering. To be fast, it reads only the
start and end of each file, and a dishonest host could send any value. Use the
script when it matters.

Two things can make the game refuse a copy that looks fine:

- A mod that saves files into its own folder no longer matches the host's.
- The map's name has other characters than the letters A to Z, digits, spaces,
  `.`, `_` and `-`, starts or ends with a dot or a space, or is longer than 63
  characters. The game accepts no such name from a host.

If a party starts a match on a map after you joined, the game checks only that
you have the map, not its version.
