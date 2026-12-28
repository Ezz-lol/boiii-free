#!/usr/bin/env python3
"""Check that everyone has the same copy of a map or mod.

The person who shares a map or mod runs ``create``, which writes a list of the
SHA-256 hash of every file. Everyone else runs ``verify``, which compares their
own copy with that list. Nothing in the folder is run, changed or deleted.

A list that travels with the files proves nothing by itself: whoever changes the
files can change the list too. That is why both commands show the hash of the
list. Compare that hash over another channel, for example by reading it aloud.
See docs/sharing-maps.md for a guide.

Examples::

    python share_content.py create "C:\\Games\\BO3\\usermaps\\zm_example"
    python share_content.py verify "C:\\Games\\BO3\\usermaps\\zm_example" \
zm_example.sha256 --list-hash "1a2b3c4d ..."

Exit codes::

    0  the list was written, or every file matches it
    1  do not play: something differs, or there are programs inside
    2  nothing was checked: wrong use, or a folder or list that is not accepted
"""

from __future__ import annotations

import argparse
import hashlib
import re
import sys
from collections.abc import Mapping, Sequence
from dataclasses import dataclass
from pathlib import Path
from typing import Optional

from trust_mod import FolderHash, TrustError, hash_folder

EXIT_OK = 0
EXIT_DIFFERENT = 1
EXIT_ERROR = 2

MAX_LIST_SIZE = 32 * 1024 * 1024
# The format of the sha256sum tool: hash, two spaces, path
LINE_PATTERN = re.compile(r"(?P<hash>[0-9a-f]{64})  (?P<path>.+)")
HASH_PATTERN = re.compile(r"[0-9a-f]{64}")


class ShareError(Exception):
    """A problem to report to the user in one line, without a traceback."""


@dataclass(frozen=True)
class Comparison:
    """How a folder differs from a list. Every entry is a relative path."""

    missing: tuple[str, ...]
    changed: tuple[str, ...]
    extra: tuple[str, ...]

    @property
    def is_match(self) -> bool:
        """Whether the folder holds exactly the files in the list."""
        return not (self.missing or self.changed or self.extra)


def check_listed_path(path: str) -> None:
    """Refuse a path that could mean anything but a file inside the folder.

    The paths are only compared, never opened. This check is here so that a
    hostile list is reported as one, and stays harmless if that ever changes.

    Raises:
        ShareError: The path is absolute, leads out of the folder, or is one
            that Windows could read in two ways.
    """
    parts = path.split("/")
    if (
        # Also covers "C:" drives, "\\host\share" and "file:stream"
        any(char in "\\:" or not char.isprintable() for char in path)
        # An empty part means a leading, trailing or double slash. The last
        # check covers "." and ".." too
        or any(not part or part.endswith((".", " ")) for part in parts)
    ):
        raise ShareError(f"the list holds a path that is not allowed: {ascii(path)}")


def format_list(hashes: Mapping[str, str]) -> bytes:
    """Return the bytes of a list, checked by reading them back."""
    lines = [f"{digest}  {path}\n" for path, digest in sorted(hashes.items())]
    data = "".join(lines).encode("utf-8")
    if parse_list(data) != dict(hashes):
        raise ShareError("the file names cannot be written to a list")
    return data


def parse_list(data: bytes) -> dict[str, str]:
    """Read a list and return the hash of each path in it.

    The list may come from anyone, so a single odd line refuses all of it.

    Raises:
        ShareError: The list is empty, too large, malformed or unsafe.
    """
    if len(data) > MAX_LIST_SIZE:
        raise ShareError("the list is too large")
    try:
        text = data.decode("utf-8")
    except UnicodeDecodeError:
        raise ShareError("the list is not UTF-8 text") from None
    if not text:
        raise ShareError("the list is empty")
    if not text.endswith("\n"):
        raise ShareError("the list is cut off: its last line has no end")

    hashes: dict[str, str] = {}
    seen: set[str] = set()
    for number, line in enumerate(text[:-1].split("\n"), start=1):
        match = LINE_PATTERN.fullmatch(line)
        if match is None:
            raise ShareError(f"line {number} of the list is malformed")
        path = match["path"]
        check_listed_path(path)
        # Windows sees names that differ only in case as the same file
        if path.casefold() in seen:
            raise ShareError(f"the list names {ascii(path)} twice")
        seen.add(path.casefold())
        hashes[path] = match["hash"]
    return hashes


def file_hashes(folder: FolderHash) -> dict[str, str]:
    """Return the SHA-256 of every file in a hashed folder, in hex."""
    return {file.path: file.sha256.hex() for file in folder.files}


def compare(expected: Mapping[str, str], actual: Mapping[str, str]) -> Comparison:
    """Compare the hashes in a list with those of a folder."""
    return Comparison(
        missing=tuple(sorted(expected.keys() - actual.keys())),
        changed=tuple(
            sorted(
                path
                for path in expected.keys() & actual.keys()
                if expected[path] != actual[path]
            )
        ),
        extra=tuple(sorted(actual.keys() - expected.keys())),
    )


def parse_list_hash(text: str) -> str:
    """Read a hash that a person typed, with or without spaces.

    Raises:
        argparse.ArgumentTypeError: It is not a full SHA-256 hash.
    """
    digest = "".join(text.split()).lower()
    if not HASH_PATTERN.fullmatch(digest):
        raise argparse.ArgumentTypeError(
            "must be 64 characters, 0 to 9 and a to f; spaces are ignored"
        )
    return digest


def readable_hash(digest: str) -> str:
    """Split a hash into groups of 8, which are easier to read aloud."""
    return " ".join(digest[i : i + 8] for i in range(0, len(digest), 8))


def print_paths(title: str, paths: Sequence[str]) -> None:
    """Print a titled list of paths, or nothing if there are none."""
    if paths:
        print(f"{title}:")
        for path in paths:
            # ascii() defuses characters that would reorder or hide text
            print(f"  {ascii(path)}")


def programs_are_allowed(folder: FolderHash, allow_programs: bool) -> bool:
    """Report any programs in the folder and return whether to go on."""
    programs = [file.path for file in folder.files if file.is_program]
    print_paths("Programs, DLLs or script files", programs)
    if programs and not allow_programs:
        print(
            "Refused: a map or mod should not need these, and they can take over "
            "your PC.\nRead docs/trusting-mods.md before you use --allow-programs."
        )
        return False
    return True


def command_create(arguments: argparse.Namespace) -> int:
    """Handle ``create``: write the list for a folder."""
    folder: Path = arguments.folder.resolve()
    output: Path = (arguments.output or Path(f"{folder.name}.sha256")).resolve()
    if output.is_relative_to(folder):
        raise ShareError("write the list outside the folder, or it changes the folder")

    hashed = hash_folder(arguments.folder)
    if not hashed.files:
        raise ShareError("the folder is empty")
    if not programs_are_allowed(hashed, arguments.allow_programs):
        return EXIT_DIFFERENT

    data = format_list(file_hashes(hashed))
    try:
        # "x" refuses to replace a file that is already there
        with open(output, "xb") as file:
            file.write(data)
    except FileExistsError:
        raise ShareError(f"{output} already exists; choose another --output") from None

    print(f"Wrote {len(hashed.files)} files to {output}")
    print("Hash of this list, to tell the others over another channel:")
    print(f"  {readable_hash(hashlib.sha256(data).hexdigest())}")
    return EXIT_OK


def command_verify(arguments: argparse.Namespace) -> int:
    """Handle ``verify``: compare a folder with a list."""
    # Read once, so that the bytes that are hashed are also the ones used
    with open(arguments.list, "rb") as file:
        data = file.read(MAX_LIST_SIZE + 1)
    list_hash = hashlib.sha256(data).hexdigest()
    print(f"Hash of the list:\n  {readable_hash(list_hash)}")
    if arguments.list_hash is not None and arguments.list_hash != list_hash:
        print("DIFFERENT LIST: this is not the list whose hash you were given.")
        return EXIT_DIFFERENT

    expected = parse_list(data)
    hashed = hash_folder(arguments.folder)
    allowed = programs_are_allowed(hashed, arguments.allow_programs)
    result = compare(expected, file_hashes(hashed))
    print_paths("Missing", result.missing)
    print_paths("Changed", result.changed)
    print_paths("Not in the list", result.extra)
    if not result.is_match:
        print("DIFFERENT: do not play with this copy. Get a fresh one.")
    if not (allowed and result.is_match):
        return EXIT_DIFFERENT

    print(f"All {len(expected)} files match the list.")
    if arguments.list_hash is None:
        print(
            "Now compare the hash of the list with the one its maker reads to "
            "you.\nUntil then, this only shows that the copy is complete."
        )
    return EXIT_OK


def build_parser() -> argparse.ArgumentParser:
    """Describe the command line."""
    parser = argparse.ArgumentParser(
        description="Check that everyone has the same copy of a map or mod.",
        epilog="Exit codes: 0 all good, 1 do not play, 2 nothing was checked. "
        "Read docs/sharing-maps.md for a guide.",
    )
    commands = parser.add_subparsers(dest="command", required=True)

    # Options that both commands have
    shared = argparse.ArgumentParser(add_help=False)
    shared.add_argument("folder", type=Path, help="folder of the map or mod")
    shared.add_argument(
        "--allow-programs",
        action="store_true",
        help="accept .exe, .dll and similar files, which can take over a PC",
    )

    create = commands.add_parser(
        "create", parents=[shared], help="write the list for a folder"
    )
    create.add_argument(
        "--output", type=Path, help="list to write (default: <folder name>.sha256)"
    )
    create.set_defaults(run=command_create)

    verify = commands.add_parser(
        "verify", parents=[shared], help="compare a folder with a list"
    )
    verify.add_argument("list", type=Path, help="list made by create")
    verify.add_argument(
        "--list-hash",
        type=parse_list_hash,
        metavar="HASH",
        help="hash of the list, as its maker told you over another channel",
    )
    verify.set_defaults(run=command_verify)
    return parser


def main(arguments: Optional[Sequence[str]] = None) -> int:
    """Run the command line and return the exit code."""
    parsed = build_parser().parse_args(arguments)
    try:
        exit_code: int = parsed.run(parsed)
    except (ShareError, TrustError, OSError) as error:
        print(f"error: {error}", file=sys.stderr)
        return EXIT_ERROR
    return exit_code


if __name__ == "__main__":
    sys.exit(main())
