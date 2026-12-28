#!/usr/bin/env python3
"""Choose which mods and maps may use the game's restricted Lua functions.

The game blocks file access, web requests, programs and DLLs for every mod and
map whose files do not match an entry in the trust file, by default
``%LOCALAPPDATA%\\boiii\\trusted_mods.txt``. This tool fingerprints a folder and
edits that file. It only ever *reads* the folder: nothing in it is run or
imported.

Trusted code is not sandboxed. Trust a mod the way you would trust an .exe.
See docs/trusting-mods.md for a guide and the exact file formats.

Examples::

    python trust_mod.py hash "C:\\Games\\BO3\\mods\\some_mod"
    python trust_mod.py add "C:\\Games\\BO3\\mods\\some_mod"
    python trust_mod.py list
    python trust_mod.py remove some_mod

The hashing functions can be imported by other scripts::

    from trust_mod import hash_folder
"""

from __future__ import annotations

import argparse
import hashlib
import os
import re
import stat
import sys
import tempfile
from collections.abc import Iterator, Sequence
from dataclasses import dataclass
from pathlib import Path
from typing import Optional

# --- Folder hash -----------------------------------------------------------
# src/common/utils/folder_hash.cpp must give the same result for every folder.
# tests/test_trust_mod.py compares the two.

FOLDER_HASH_TAG = b"boiii-folder-hash-v1\n"
MAX_FILES = 100_000
READ_SIZE = 1024 * 1024

# --- Trust file ------------------------------------------------------------
# src/common/utils/trust_file.cpp must accept exactly the same files.

TRUST_FILE_HEADER = "boiii-trusted-mods 1\n"
MAX_TRUST_FILE_SIZE = 64 * 1024
MAX_LABEL_LENGTH = 80
ENTRY_PATTERN = re.compile(
    r"(?P<hash>[0-9a-f]{64}) "
    r"(?P<size>0|[1-9][0-9]{0,14}) "
    r"(?P<label>[!-~](?:[ -~]{0,78}[!-~])?)"
)

PROGRAM_SUFFIXES = frozenset(
    ".bat .cmd .com .cpl .dll .exe .hta .js .lnk .msi .ocx .ps1 .scr .sys .vbs".split()
)


class TrustError(Exception):
    """A problem to report to the user in one line, without a traceback."""


@dataclass(frozen=True)
class FileHash:
    """One file inside a hashed folder."""

    path: str
    """Relative to the folder, separated by ``/``, case exactly as on disk."""
    size: int
    sha256: bytes
    is_program: bool
    """Named like a Windows program or library, or starting like one."""


@dataclass(frozen=True)
class FolderHash:
    """The fingerprint of a folder and of every file in it."""

    sha256: str
    size: int
    files: tuple[FileHash, ...]


@dataclass(frozen=True)
class TrustEntry:
    """One line of the trust file."""

    sha256: str
    size: int
    label: str


def _is_link(status: os.stat_result) -> bool:
    """Return whether an ``lstat`` result is a symlink, junction or the like."""
    # Only Windows has file attributes. Junctions are not symlinks to Python,
    # but like every link on Windows they are reparse points.
    attributes = getattr(status, "st_file_attributes", 0)
    return stat.S_ISLNK(status.st_mode) or bool(
        attributes & stat.FILE_ATTRIBUTE_REPARSE_POINT
    )


def _check_name(name: str, parent: str) -> None:
    """Refuse names that Windows could read as a different file."""
    if (
        name.endswith((".", " "))
        or any(char in "\\/:" or char < " " or char == "\x7f" for char in name)
        or not _is_valid_unicode(name)
    ):
        raise TrustError(f"name {ascii(name)} inside {ascii(parent)} is not allowed")


def _is_valid_unicode(text: str) -> bool:
    """Return whether the text can be written as UTF-8."""
    try:
        text.encode("utf-8")
    except UnicodeEncodeError:
        return False
    return True


def _walk(folder: Path, prefix: str = "") -> Iterator[tuple[str, Path]]:
    """Yield ``(relative path, full path)`` of every file, refusing links."""
    with os.scandir(folder) as entries:
        names = [entry.name for entry in entries]

    for name in names:
        _check_name(name, prefix)
        path = folder / name
        relative = prefix + name
        status = os.lstat(path)
        if _is_link(status):
            raise TrustError(f"{ascii(relative)} is a link; links are refused")
        if stat.S_ISDIR(status.st_mode):
            yield from _walk(path, relative + "/")
        elif stat.S_ISREG(status.st_mode):
            yield relative, path
        else:
            raise TrustError(f"{ascii(relative)} is not an ordinary file")


def _hash_file(relative: str, path: Path) -> FileHash:
    """Hash one file, checking that it stays the same while it is read."""
    digest = hashlib.sha256()
    size = 0
    start = b""
    with open(path, "rb") as file:
        opened = os.fstat(file.fileno())
        # Catches a file swapped for a link since the folder was listed
        if _is_link(os.lstat(path)):
            raise TrustError(f"{ascii(relative)} changed while it was read")
        while chunk := file.read(READ_SIZE):
            start = start or chunk[:2]
            digest.update(chunk)
            size += len(chunk)
        after = os.fstat(file.fileno())
    if size != opened.st_size or after.st_mtime_ns != opened.st_mtime_ns:
        raise TrustError(f"{ascii(relative)} changed while it was read")

    suffix = os.path.splitext(relative)[1].lower()
    return FileHash(
        path=relative,
        size=size,
        sha256=digest.digest(),
        # Every Windows program and DLL starts with "MZ", whatever its name
        is_program=suffix in PROGRAM_SUFFIXES or start == b"MZ",
    )


def _ascii_lower(text: str) -> str:
    """Lower-case A to Z only, so that C++ and Python agree on the result."""
    return "".join(char.lower() if "A" <= char <= "Z" else char for char in text)


def combine_hashes(files: Sequence[FileHash]) -> str:
    """Return the folder hash, in hex, for the hashes of all its files."""
    digest = hashlib.sha256(FOLDER_HASH_TAG)
    digest.update(len(files).to_bytes(8, "little"))
    for file in sorted(files, key=lambda file: file.path.encode("utf-8")):
        path = file.path.encode("utf-8")
        digest.update(len(path).to_bytes(8, "little"))
        digest.update(path)
        digest.update(file.size.to_bytes(8, "little"))
        digest.update(file.sha256)
    return digest.hexdigest()


def hash_folder(folder: Path) -> FolderHash:
    """Fingerprint every file in a folder without running or importing any.

    Raises:
        TrustError: The folder holds a link, an odd name or an unreadable
            file, or a file changed while it was read.
    """
    try:
        status = os.lstat(folder)
        if _is_link(status) or not stat.S_ISDIR(status.st_mode):
            raise TrustError(f"{ascii(str(folder))} is not an ordinary folder")

        found: list[tuple[str, Path]] = []
        for item in _walk(folder):
            found.append(item)
            if len(found) > MAX_FILES:
                raise TrustError("the folder holds too many files")
        if len({_ascii_lower(relative) for relative, _ in found}) != len(found):
            raise TrustError("two names differ only in upper and lower case")

        files = tuple(_hash_file(relative, path) for relative, path in found)
    except OSError as error:
        raise TrustError(f"cannot read the folder: {error}") from error

    return FolderHash(
        sha256=combine_hashes(files),
        size=sum(file.size for file in files),
        files=tuple(sorted(files, key=lambda file: file.path.encode("utf-8"))),
    )


def default_trust_file() -> Path:
    """Return where the game looks for the trust file."""
    local_app_data = os.environ.get("LOCALAPPDATA")
    if not local_app_data:
        raise TrustError("LOCALAPPDATA is not set; use --trust-file to name the file")
    return Path(local_app_data) / "boiii" / "trusted_mods.txt"


def parse_trust_file(data: bytes) -> list[TrustEntry]:
    """Read a trust file as strictly as the game does.

    Raises:
        TrustError: Anything is out of place. The game would trust nothing.
    """
    malformed = TrustError("the trust file is malformed, so the game trusts nothing")
    if len(data) > MAX_TRUST_FILE_SIZE:
        raise malformed
    try:
        text = data.decode("ascii")
    except UnicodeDecodeError:
        raise malformed from None
    if not text.startswith(TRUST_FILE_HEADER) or not text.endswith("\n"):
        raise malformed

    entries: list[TrustEntry] = []
    for line in text[len(TRUST_FILE_HEADER) :].split("\n")[:-1]:
        match = ENTRY_PATTERN.fullmatch(line)
        if match is None:
            raise malformed
        entries.append(TrustEntry(match["hash"], int(match["size"]), match["label"]))
    if len({entry.sha256 for entry in entries}) != len(entries):
        raise malformed
    return entries


def format_trust_file(entries: Sequence[TrustEntry]) -> bytes:
    """Return the bytes of a trust file, checked by reading them back."""
    lines = [f"{entry.sha256} {entry.size} {entry.label}\n" for entry in entries]
    data = (TRUST_FILE_HEADER + "".join(lines)).encode("ascii")
    if parse_trust_file(data) != list(entries):
        raise TrustError("the entries cannot be written to a trust file")
    return data


def load_entries(trust_file: Path) -> list[TrustEntry]:
    """Read the trust file; a missing one holds no entries."""
    try:
        with open(trust_file, "rb") as file:
            return parse_trust_file(file.read(MAX_TRUST_FILE_SIZE + 1))
    except FileNotFoundError:
        return []
    except OSError as error:
        raise TrustError(f"cannot read the trust file: {error}") from error


def save_entries(trust_file: Path, entries: Sequence[TrustEntry]) -> None:
    """Replace the trust file in one step, so it is never half written."""
    data = format_trust_file(entries)
    try:
        trust_file.parent.mkdir(parents=True, exist_ok=True)
        descriptor, temporary = tempfile.mkstemp(
            dir=trust_file.parent, prefix=trust_file.name, suffix=".tmp"
        )
        try:
            with open(descriptor, "wb") as file:
                file.write(data)
                file.flush()
                os.fsync(file.fileno())
            os.replace(temporary, trust_file)
        except BaseException:
            os.unlink(temporary)
            raise
    except OSError as error:
        raise TrustError(f"cannot write the trust file: {error}") from error


def make_label(text: str) -> str:
    """Check a label, which the trust file limits to plain ASCII."""
    label = text.strip()
    if not re.fullmatch(rf"[ -~]{{1,{MAX_LABEL_LENGTH}}}", label):
        raise TrustError(
            f"label {ascii(text)} must be 1 to {MAX_LABEL_LENGTH} plain English "
            "letters, digits or symbols; choose one with --label"
        )
    return label


def print_summary(folder: FolderHash) -> None:
    """Print a folder's fingerprint and warn about programs inside it."""
    print(f"{folder.sha256} {folder.size}")
    print(f"{len(folder.files)} files, {folder.size} bytes", file=sys.stderr)
    programs = [file.path for file in folder.files if file.is_program]
    if programs:
        print(
            "WARNING: programs or DLLs inside. Once trusted, a mod can run them "
            "with your user account:",
            file=sys.stderr,
        )
        for path in programs:
            # ascii() also defuses characters that reorder or hide text
            print(f"  {ascii(path)}", file=sys.stderr)


def command_hash(arguments: argparse.Namespace) -> None:
    """Handle ``hash``: show a fingerprint and change nothing."""
    print_summary(hash_folder(arguments.folder))


def command_add(arguments: argparse.Namespace) -> None:
    """Handle ``add``: trust the folder exactly as it is now."""
    trust_file: Path = arguments.trust_file or default_trust_file()
    entries = load_entries(trust_file)
    label = make_label(arguments.label or arguments.folder.resolve().name)
    folder = hash_folder(arguments.folder)
    if not folder.files:
        raise TrustError("the folder is empty")
    print_summary(folder)

    # An older version under the same label loses its trust
    kept = [
        entry
        for entry in entries
        if entry.label != label and entry.sha256 != folder.sha256
    ]
    save_entries(trust_file, [*kept, TrustEntry(folder.sha256, folder.size, label)])
    print(f"Trusted as {label!r} in {trust_file}. Restart the game.", file=sys.stderr)


def command_list(arguments: argparse.Namespace) -> None:
    """Handle ``list``: show every entry."""
    trust_file: Path = arguments.trust_file or default_trust_file()
    entries = load_entries(trust_file)
    for entry in entries:
        print(f"{entry.sha256} {entry.size} {entry.label}")
    if not entries:
        print("Nothing is trusted.", file=sys.stderr)


def command_remove(arguments: argparse.Namespace) -> None:
    """Handle ``remove``: stop trusting one entry."""
    trust_file: Path = arguments.trust_file or default_trust_file()
    entries = load_entries(trust_file)
    kept = [
        entry for entry in entries if arguments.entry not in (entry.label, entry.sha256)
    ]
    if len(kept) == len(entries):
        raise TrustError(f"no entry has the label or hash {ascii(arguments.entry)}")
    save_entries(trust_file, kept)
    print(
        f"Removed {ascii(arguments.entry)} from {trust_file}. Restart the game.",
        file=sys.stderr,
    )


def build_parser() -> argparse.ArgumentParser:
    """Describe the command line."""
    parser = argparse.ArgumentParser(
        description="Choose which mods and maps may use restricted Lua functions.",
        epilog="Trusted code is not sandboxed. Read docs/trusting-mods.md first.",
    )
    parser.add_argument(
        "--trust-file",
        type=Path,
        help=r"file to edit (default: %%LOCALAPPDATA%%\boiii\trusted_mods.txt)",
    )
    commands = parser.add_subparsers(dest="command", required=True)

    hash_parser = commands.add_parser("hash", help="show a folder's fingerprint")
    hash_parser.add_argument("folder", type=Path)
    hash_parser.set_defaults(run=command_hash)

    add_parser = commands.add_parser("add", help="trust a folder as it is now")
    add_parser.add_argument("folder", type=Path)
    add_parser.add_argument("--label", help="name to show (default: the folder's)")
    add_parser.set_defaults(run=command_add)

    list_parser = commands.add_parser("list", help="show what is trusted")
    list_parser.set_defaults(run=command_list)

    remove_parser = commands.add_parser("remove", help="stop trusting an entry")
    remove_parser.add_argument("entry", help="its label or its full hash")
    remove_parser.set_defaults(run=command_remove)
    return parser


def main(arguments: Optional[Sequence[str]] = None) -> int:
    """Run the command line and return the exit code."""
    parsed = build_parser().parse_args(arguments)
    try:
        parsed.run(parsed)
    except TrustError as error:
        print(f"error: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
