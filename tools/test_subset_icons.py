#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell
"""
Self-test for tools/subset_icons.py (the icon-font pre-commit hook).

--check must fail on a stale subset, on a hand-edited Icons.qml and on a bad
input, and pass on a current tree. Each case runs the script on a copy of the
inputs and outputs in a temporary directory (--root). The upstream files come
from the script's download cache, so the first run needs the network.

    python tools/test_subset_icons.py
"""

import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
SCRIPT = REPO / "tools/subset_icons.py"
DESIGN = Path("src/ui/qml/design")
SUBSET = DESIGN / "fonts/MaterialSymbolsRounded.ttf"
ICONS_QML = DESIGN / "Icons.qml"
NAMES = DESIGN / "icons.txt"
# Everything the script reads or writes.
TREE = (
    DESIGN / "icons.txt",
    ICONS_QML,
    DESIGN / "fonts",
    Path("packaging/licenses/fonts"),
)


def run(root: Path, *args: str) -> subprocess.CompletedProcess[str]:
    return subprocess.run(
        [sys.executable, str(SCRIPT), "--root", str(root), *args],
        capture_output=True,
        text=True,
        check=False,
    )


class SubsetIconsTest(unittest.TestCase):
    def setUp(self) -> None:
        scratch = tempfile.TemporaryDirectory()
        self.addCleanup(scratch.cleanup)
        self.root = Path(scratch.name)
        for relative in TREE:
            source, target = REPO / relative, self.root / relative
            if source.is_dir():
                shutil.copytree(source, target)
            else:
                target.parent.mkdir(parents=True, exist_ok=True)
                shutil.copyfile(source, target)

    def append_name(self, name: str) -> None:
        with (self.root / NAMES).open("a", encoding="utf-8") as names:
            names.write(f"{name}\n")

    def assert_check(self, status: int, *in_stderr: str) -> None:
        result = run(self.root, "--check")
        self.assertEqual(result.returncode, status, result.stderr)
        for text in in_stderr:
            self.assertIn(text, result.stderr)

    def test_current_tree_passes(self) -> None:
        self.assert_check(0)

    def test_new_name_makes_subset_and_icons_stale(self) -> None:
        subset_before = (self.root / SUBSET).read_bytes()
        self.append_name("home")
        self.assert_check(1, str(SUBSET), str(ICONS_QML))
        # --check writes nothing.
        self.assertEqual((self.root / SUBSET).read_bytes(), subset_before)

    def test_removed_name_makes_subset_stale(self) -> None:
        names = self.root / NAMES
        names.write_text(names.read_text(encoding="utf-8").replace("\nsearch\n", "\n"))
        self.assert_check(1, str(SUBSET), str(ICONS_QML))

    def test_changed_subset_is_stale(self) -> None:
        subset = self.root / SUBSET
        subset.write_bytes(subset.read_bytes()[:-1])
        result = run(self.root, "--check")
        self.assertEqual(result.returncode, 1, result.stderr)
        self.assertIn(str(SUBSET), result.stderr)
        self.assertNotIn(str(ICONS_QML), result.stderr)

    def test_hand_edited_icons_qml_is_stale(self) -> None:
        icons = self.root / ICONS_QML
        icons.write_text(
            icons.read_text(encoding="utf-8").replace("\\ue145", "\\ue146")
        )
        self.assert_check(1, str(ICONS_QML))

    def test_write_makes_a_stale_tree_current(self) -> None:
        self.append_name("home")
        result = run(self.root)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn(
            'readonly property string home: "',
            (self.root / ICONS_QML).read_text(encoding="utf-8"),
        )
        self.assert_check(0)

    def test_unknown_name_is_an_error(self) -> None:
        self.append_name("no_such_icon")
        self.assert_check(2, "'no_such_icon' is not a Material Symbols icon")

    def test_name_qml_rejects_is_an_error(self) -> None:
        # "delete" is an icon, but a JavaScript reserved word; "10k" starts
        # with a digit.
        self.append_name("delete")
        self.append_name("10k")
        self.assert_check(
            2, "'delete' is not a QML property name", "'10k' is not a QML property name"
        )

    def test_duplicate_name_is_an_error(self) -> None:
        self.append_name("search")
        self.assert_check(2, "'search' is listed twice")

    def test_changed_inter_is_an_error(self) -> None:
        inter = self.root / DESIGN / "fonts/Inter-Medium.ttf"
        inter.write_bytes(inter.read_bytes() + b"\0")
        self.assert_check(2, "Inter-Medium.ttf: SHA-256 differs")

    def test_unlisted_font_is_an_error(self) -> None:
        shutil.copyfile(self.root / SUBSET, self.root / DESIGN / "fonts/Extra.ttf")
        self.assert_check(2, "Extra.ttf: a font")


if __name__ == "__main__":
    sys.exit(
        unittest.main(argv=sys.argv[:1], exit=False).result.wasSuccessful() is False
    )
