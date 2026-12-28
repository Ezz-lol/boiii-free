"""Tests for scripts/trust_mod.py.

Run from the repository root::

    python -m unittest -v tests/test_trust_mod.py

``sh tests/trust_test.sh`` also builds the game's C++ code and sets
``FOLDER_HASH_TEST`` to it, so the tests can prove that both agree. Without that
variable, the comparisons with C++ are skipped.
"""

from __future__ import annotations

import contextlib
import io
import json
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from typing import Optional
from unittest import mock

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "scripts"))

import trust_mod  # noqa: E402  (needs the path above)

VECTORS = json.loads(
    (ROOT / "tests" / "folder_hash_vectors.json").read_text(encoding="utf-8")
)
CPP_PROGRAM = os.environ.get("FOLDER_HASH_TEST")


def write_files(folder: Path, files: dict[str, bytes]) -> None:
    """Create a folder with the given files."""
    folder.mkdir(parents=True, exist_ok=True)
    for name, content in files.items():
        path = folder / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(content)


def run_cpp(command: str, path: Path) -> Optional[str]:
    """Return the output of the C++ test program, or None if it refused."""
    assert CPP_PROGRAM is not None
    result = subprocess.run(
        [CPP_PROGRAM, command, str(path)],
        capture_output=True,
        encoding="utf-8",
        check=False,
    )
    if result.returncode not in (0, 1):
        raise AssertionError(f"C++ program crashed: {result.stderr}")
    return result.stdout if result.returncode == 0 else None


class TemporaryFolderTest(unittest.TestCase):
    """Gives every test an empty folder."""

    def setUp(self) -> None:
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name).resolve()
        self.mod = self.root / "mod"
        self.trust_file = self.root / "boiii" / "trusted_mods.txt"

    def hash_both(self, folder: Path) -> str:
        """Hash in Python, and in C++ if it was built; both must agree."""
        result = trust_mod.hash_folder(folder)
        if CPP_PROGRAM:
            self.assertEqual(
                run_cpp("hash", folder), f"{result.sha256} {result.size}\n"
            )
        return result.sha256

    def assert_refused(self, folder: Path) -> None:
        """Check that neither Python nor C++ gives the folder a hash."""
        with self.assertRaises(trust_mod.TrustError):
            trust_mod.hash_folder(folder)
        if CPP_PROGRAM:
            self.assertIsNone(run_cpp("hash", folder))


class FolderHashTest(TemporaryFolderTest):
    """The folder hash and its agreement with the C++ code."""

    def test_shared_vectors(self) -> None:
        for vector in VECTORS:
            with self.subTest(vector["name"]):
                folder = self.root / vector["name"]
                write_files(
                    folder,
                    {
                        name: bytes.fromhex(content)
                        for name, content in vector["files"].items()
                    },
                )
                self.assertEqual(self.hash_both(folder), vector["sha256"])

    def test_every_change_gives_a_new_hash(self) -> None:
        original = {"init.lua": b"print(1)", "zone/mod.ff": b"\0\1", "empty": b""}
        changes = {
            "original": original,
            "changed byte": {**original, "zone/mod.ff": b"\0\2"},
            "added byte": {**original, "zone/mod.ff": b"\0\1\0"},
            "added file": {**original, "new.lua": b""},
            "removed file": {"init.lua": b"print(1)", "zone/mod.ff": b"\0\1"},
            "renamed file": {
                "init2.lua": b"print(1)",
                "zone/mod.ff": b"\0\1",
                "empty": b"",
            },
            "moved file": {"init.lua": b"print(1)", "mod.ff": b"\0\1", "empty": b""},
            "changed case": {
                "Init.lua": b"print(1)",
                "zone/mod.ff": b"\0\1",
                "empty": b"",
            },
            "swapped contents": {
                "init.lua": b"\0\1",
                "zone/mod.ff": b"print(1)",
                "empty": b"",
            },
        }
        hashes = set()
        for name, files in changes.items():
            with self.subTest(name):
                write_files(self.root / name, files)
                hashes.add(self.hash_both(self.root / name))
        self.assertEqual(len(hashes), len(changes))

    def test_large_file_spans_several_reads(self) -> None:
        write_files(self.mod, {"big.ff": bytes(range(256)) * 9000})
        self.hash_both(self.mod)

    def test_folder_location_does_not_matter(self) -> None:
        files = {"a/b.lua": b"x"}
        write_files(self.root / "one", files)
        write_files(self.root / "two" / "three", files)
        self.assertEqual(
            self.hash_both(self.root / "one"),
            self.hash_both(self.root / "two" / "three"),
        )

    def test_missing_folder_and_file_are_refused(self) -> None:
        self.assert_refused(self.root / "missing")
        write_files(self.root, {"file": b""})
        self.assert_refused(self.root / "file")

    @unittest.skipIf(os.name == "nt", "links need extra rights on Windows")
    def test_links_are_refused(self) -> None:
        write_files(self.root / "outside", {"secret.txt": b"secret"})
        for name, target in {
            "file link": "../outside/secret.txt",
            "folder link": "../outside",
            "broken link": "missing",
            "link inside": "init.lua",
        }.items():
            with self.subTest(name):
                folder = self.root / name
                write_files(folder, {"init.lua": b""})
                (folder / "link").symlink_to(target)
                self.assert_refused(folder)
        (self.root / "root link").symlink_to("outside")
        self.assert_refused(self.root / "root link")

    @unittest.skipIf(os.name == "nt", "Windows cannot create these names")
    def test_ambiguous_names_are_refused(self) -> None:
        for name in ("a\\b", "a:b", "a.", "a ", "a\nb", "a\x7f"):
            with self.subTest(name=name):
                folder = self.root / name.encode().hex()
                write_files(folder, {name: b""})
                self.assert_refused(folder)
        write_files(self.root / "case", {"A.lua": b"", "a.lua": b""})
        self.assert_refused(self.root / "case")

    @unittest.skipUnless(hasattr(os, "mkfifo"), "needs named pipes")
    def test_special_files_are_refused(self) -> None:
        self.mod.mkdir()
        os.mkfifo(self.mod / "pipe")
        self.assert_refused(self.mod)

    def test_programs_are_found_by_name_and_content(self) -> None:
        write_files(
            self.mod,
            {"a.DLL": b"", "hidden.dat": b"MZ\x90", "init.lua": b"M", "z.ff": b"ZM"},
        )
        programs = [
            file.path
            for file in trust_mod.hash_folder(self.mod).files
            if file.is_program
        ]
        self.assertEqual(programs, ["a.DLL", "hidden.dat"])


class TrustFileTest(TemporaryFolderTest):
    """The trust file and the commands that edit it."""

    def run_tool(self, *arguments: str) -> tuple[int, str, str]:
        """Run a command and return its exit code and what it printed."""
        output, errors = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(output), contextlib.redirect_stderr(errors):
            code = trust_mod.main(["--trust-file", str(self.trust_file), *arguments])
        return code, output.getvalue(), errors.getvalue()

    def test_add_list_remove(self) -> None:
        write_files(self.mod, {"init.lua": b"1"})
        fingerprint = self.hash_both(self.mod)

        self.assertEqual(self.run_tool("add", str(self.mod))[0], 0)
        self.assertEqual(self.run_tool("list")[1], f"{fingerprint} 1 mod\n")
        if CPP_PROGRAM:
            self.assertEqual(run_cpp("read", self.trust_file), f"{fingerprint} 1 mod\n")

        self.assertEqual(self.run_tool("remove", "mod")[0], 0)
        self.assertEqual(self.run_tool("list")[1], "")
        if CPP_PROGRAM:
            self.assertEqual(run_cpp("read", self.trust_file), "")

    def test_update_replaces_the_old_version(self) -> None:
        write_files(self.mod, {"init.lua": b"1"})
        self.run_tool("add", str(self.mod))
        write_files(self.mod, {"init.lua": b"2"})
        self.run_tool("add", str(self.mod))
        entries = trust_mod.load_entries(self.trust_file)
        self.assertEqual(
            [entry.sha256 for entry in entries], [self.hash_both(self.mod)]
        )

    def test_remove_by_hash_leaves_the_others(self) -> None:
        write_files(self.root / "one", {"a": b"1"})
        write_files(self.root / "two", {"a": b"2"})
        self.run_tool("add", str(self.root / "one"))
        self.run_tool("add", str(self.root / "two"), "--label", "Second (v2)")
        self.run_tool("remove", trust_mod.hash_folder(self.root / "one").sha256)
        labels = [entry.label for entry in trust_mod.load_entries(self.trust_file)]
        self.assertEqual(labels, ["Second (v2)"])

    def test_hash_changes_nothing(self) -> None:
        write_files(self.mod, {"evil.dll": b"MZ"})
        code, output, errors = self.run_tool("hash", str(self.mod))
        self.assertEqual((code, output), (0, f"{self.hash_both(self.mod)} 2\n"))
        self.assertIn("WARNING", errors)
        self.assertIn("evil.dll", errors)
        self.assertFalse(self.trust_file.exists())

    def test_mistakes_are_reported_and_change_nothing(self) -> None:
        write_files(self.mod, {"a": b""})
        (self.root / "empty").mkdir()
        for arguments in (
            ("add", str(self.root / "missing")),
            ("add", str(self.root / "empty")),
            ("add", str(self.mod), "--label", "caf\xe9"),
            ("add", str(self.mod), "--label", "two\nlines"),
            ("add", str(self.mod), "--label", "x" * 81),
            ("remove", "unknown"),
        ):
            with self.subTest(arguments):
                code, _, errors = self.run_tool(*arguments)
                self.assertEqual(code, 1)
                self.assertTrue(errors.startswith("error: "))
                self.assertFalse(self.trust_file.exists())

    def test_malformed_file_is_refused_and_kept(self) -> None:
        write_files(self.mod, {"a": b""})
        header = trust_mod.TRUST_FILE_HEADER.encode()
        line = b"a" * 64 + b" 1 x\n"
        for data in (
            b"",
            b"boiii-trusted-mods 2\n",
            header + b"\n",
            header + line[:-1],
            header + line.replace(b"\n", b"\r\n"),
            header + line + line,
            header + b"a" * 64 + b" 01 x\n",
            header + b"a" * 64 + b" 1  x\n",
            header + b"a" * 64 + b" 1 x \n",
            header + b"a" * 64 + b" 1 \xc3\xa9\n",
            header + b"a" * 64 + b" 1 " + b"y" * 81 + b"\n",
            header + b"A" * 64 + b" 1 x\n",
            header + line + b"x" * trust_mod.MAX_TRUST_FILE_SIZE,
        ):
            with self.subTest(data[:120]):
                self.trust_file.parent.mkdir(exist_ok=True)
                self.trust_file.write_bytes(data)
                self.assertEqual(self.run_tool("add", str(self.mod))[0], 1)
                self.assertEqual(self.trust_file.read_bytes(), data)
                if CPP_PROGRAM:
                    self.assertIsNone(run_cpp("read", self.trust_file))

    def test_failed_write_keeps_the_old_file(self) -> None:
        write_files(self.mod, {"a": b""})
        self.run_tool("add", str(self.mod))
        before = self.trust_file.read_bytes()
        with mock.patch("os.replace", side_effect=PermissionError("in use")):
            code, _, _ = self.run_tool("remove", "mod")
        self.assertEqual(code, 1)
        self.assertEqual(self.trust_file.read_bytes(), before)
        self.assertEqual(list(self.trust_file.parent.iterdir()), [self.trust_file])

    def test_default_location(self) -> None:
        with mock.patch.dict(os.environ, {"LOCALAPPDATA": str(self.root)}):
            self.assertEqual(trust_mod.default_trust_file(), self.trust_file)
        with mock.patch.dict(os.environ, clear=True):
            with self.assertRaises(trust_mod.TrustError):
                trust_mod.default_trust_file()


if __name__ == "__main__":
    unittest.main()
