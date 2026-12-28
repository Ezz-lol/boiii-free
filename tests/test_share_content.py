"""Tests for scripts/share_content.py.

Run from the repository root::

    python -m unittest -v tests/test_share_content.py
"""

from __future__ import annotations

import contextlib
import hashlib
import io
import os
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "scripts"))

import share_content  # noqa: E402  (needs the path above)

HASH = "0" * 64


class ShareContentTest(unittest.TestCase):
    """Runs the real command line on a small map in a temporary folder."""

    def setUp(self) -> None:
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name).resolve()
        self.map = self.root / "zm_example"
        self.list = self.root / "zm_example.sha256"
        self.write("workshop.json", b"{}")
        self.write("zone/zm_example.ff", b"TAff0100")

    def write(self, name: str, content: bytes) -> None:
        """Create or replace a file of the map."""
        path = self.map / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(content)

    def run_script(self, *arguments: object) -> tuple[int, str]:
        """Return the exit code and everything that was printed."""
        output = io.StringIO()
        with contextlib.redirect_stdout(output), contextlib.redirect_stderr(output):
            code = share_content.main([str(argument) for argument in arguments])
        return code, output.getvalue()

    def create(self, *options: str) -> tuple[int, str]:
        return self.run_script("create", self.map, "--output", self.list, *options)

    def verify(self, *options: str) -> tuple[int, str]:
        return self.run_script("verify", self.map, self.list, *options)

    def list_hash(self) -> str:
        return hashlib.sha256(self.list.read_bytes()).hexdigest()

    def test_unchanged_folder_matches(self) -> None:
        code, output = self.create()
        self.assertEqual(code, 0, output)
        self.assertIn(share_content.readable_hash(self.list_hash()), output)

        code, output = self.verify()
        self.assertEqual(code, 0, output)
        self.assertIn("compare the hash of the list", output)

        code, output = self.verify("--list-hash", self.list_hash())
        self.assertEqual(code, 0, output)
        self.assertNotIn("compare the hash of the list", output)

    def test_list_has_the_sha256sum_format(self) -> None:
        self.create()
        digests = [hashlib.sha256(data).hexdigest() for data in (b"{}", b"TAff0100")]
        self.assertEqual(
            self.list.read_bytes().decode("ascii"),
            f"{digests[0]}  workshop.json\n{digests[1]}  zone/zm_example.ff\n",
        )

    def test_differences_are_named(self) -> None:
        self.write("zone/other.xpak", b"1")
        self.create()
        self.write("zone/zm_example.ff", b"TAff0101")
        self.write("zone/added.ff", b"")
        (self.map / "zone" / "other.xpak").unlink()

        code, output = self.verify()
        self.assertEqual(code, 1)
        self.assertRegex(output, r"Missing:\n  'zone/other\.xpak'\n")
        self.assertRegex(output, r"Changed:\n  'zone/zm_example\.ff'\n")
        self.assertRegex(output, r"Not in the list:\n  'zone/added\.ff'\n")
        self.assertNotIn("match the list", output)

    def test_list_hash_must_match(self) -> None:
        self.create()
        spoken = share_content.readable_hash(self.list_hash()).upper()
        self.assertEqual(self.verify("--list-hash", spoken)[0], 0)

        code, output = self.verify("--list-hash", HASH)
        self.assertEqual(code, 1)
        self.assertIn("DIFFERENT LIST", output)

        with self.assertRaises(SystemExit) as raised:
            self.verify("--list-hash", "1234")
        self.assertEqual(raised.exception.code, 2)

    def test_programs_need_the_flag(self) -> None:
        cases = {"helper.dll": b"", "run.EXE": b"", "start.bat": b"", "map.ff": b"MZ"}
        for name, content in cases.items():
            with self.subTest(name):
                self.write(name, content)
                code, output = self.create()
                self.assertEqual(code, 1)
                self.assertIn(repr(name), output)
                self.assertFalse(self.list.exists())

                self.assertEqual(self.create("--allow-programs")[0], 0)
                # Whoever receives it has to allow it as well
                self.assertEqual(self.verify()[0], 1)
                self.assertEqual(self.verify("--allow-programs")[0], 0)
                self.list.unlink()
                (self.map / name).unlink()

    @unittest.skipUnless(hasattr(os, "symlink"), "needs symbolic links")
    def test_links_are_refused(self) -> None:
        self.create()
        secret = self.root / "secret.txt"
        secret.write_bytes(b"secret")
        for target in (secret, self.root):
            link = self.map / "zone" / "link"
            try:
                link.symlink_to(target, target_is_directory=target.is_dir())
            except OSError:
                self.skipTest("this Windows account can't create links")
            with self.subTest(target=target):
                self.assertEqual(self.create()[0], 2)
                code, output = self.verify()
                self.assertEqual(code, 2)
                self.assertIn("link", output)
            link.unlink()

    def test_unsafe_or_broken_lists_are_refused(self) -> None:
        good = f"{HASH}  a.ff\n"
        paths = [
            "../a.ff",
            "zone/../../a.ff",
            "./a.ff",
            "/etc/passwd",
            "//host/share/a.ff",
            "\\\\host\\share\\a.ff",
            "C:/Windows/a.ff",
            "C:a.ff",
            "zone\\a.ff",
            "zone//a.ff",
            "zone/",
            "a.ff:stream",
            "a.ff ",
            "a.ff.",
            "a\x1b[2J.ff",
            "a\u202eff.exe",
        ]
        lists = {
            **{path: f"{HASH}  {path}\n".encode() for path in paths},
            "empty": b"",
            "blank line": f"{good}\n".encode(),
            "no line end": good[:-1].encode(),
            "Windows line end": good.replace("\n", "\r\n").encode(),
            "one space": f"{HASH} a.ff\n".encode(),
            "short hash": b"1234  a.ff\n",
            "twice": f"{good}{HASH}  A.FF\n".encode(),
            "not UTF-8": good.encode() + b"\xff\n",
        }
        for name, data in lists.items():
            with self.subTest(name):
                self.list.write_bytes(data)
                code, output = self.verify()
                self.assertEqual(code, 2, output)
                self.assertRegex(output, r"\nerror: .+\n$")
                self.assertNotIn("\x1b", output)

    def test_create_does_not_overwrite_or_change_the_folder(self) -> None:
        self.list.write_bytes(b"keep")
        self.assertEqual(self.create()[0], 2)
        self.assertEqual(self.list.read_bytes(), b"keep")

        inside = self.map / "list.sha256"
        code, _ = self.run_script("create", self.map, "--output", inside)
        self.assertEqual(code, 2)
        self.assertFalse(inside.exists())

    def test_missing_or_empty_input_is_an_error(self) -> None:
        self.assertEqual(self.verify()[0], 2)
        self.assertEqual(self.run_script("create", self.root / "nothing")[0], 2)
        empty = self.root / "empty"
        empty.mkdir()
        code, output = self.run_script("create", empty, "--output", self.list)
        self.assertEqual(code, 2)
        self.assertIn("empty", output)


if __name__ == "__main__":
    unittest.main()
