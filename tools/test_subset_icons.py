#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell
"""
Self-test for tools/subset_icons.py (the icon-font pre-commit hooks).

--check must fail on a stale subset, on a hand-edited Icons.qml and on a bad
input, and pass on a current tree; every failure that is not staleness exits
2, offline included. Each case runs the script on a copy of the inputs and
outputs in a temporary directory (--root). The upstream files come from the
script's download cache, which the first run fills (the network is needed
once); the offline cases use a copy of it and a proxy that refuses every
connection.

    python tools/test_subset_icons.py
"""

import configparser
import os
import re
import runpy
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
SCRIPT = REPO / "tools/subset_icons.py"
SUBSET_ICONS = runpy.run_path(str(SCRIPT))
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
# Discard port: every connection through this proxy is refused.
OFFLINE = {"https_proxy": "http://127.0.0.1:9", "HTTPS_PROXY": "http://127.0.0.1:9"}


def pinned_commit() -> str:
    sources = configparser.ConfigParser(interpolation=None)
    sources.read(REPO / DESIGN / "fonts/SOURCES.txt", encoding="utf-8")
    return sources["material-symbols-rounded"]["commit"]


# The script's own cache, filled by setUpModule; the offline cases copy it.
WARM_CACHE = SUBSET_ICONS["cache_dir"](None)


def run(
    root: Path, *args: str, cache: Path | None = None, offline: bool = False
) -> subprocess.CompletedProcess[str]:
    env = {
        key: value
        for key, value in os.environ.items()
        if key.lower() not in {"no_proxy", "https_proxy", "http_proxy"}
    }
    if offline:
        env |= OFFLINE
    command = [sys.executable, str(SCRIPT), "--root", str(root), *args]
    if cache is not None:
        command += ["--cache", str(cache)]
    return subprocess.run(command, capture_output=True, text=True, check=False, env=env)


def setUpModule() -> None:
    result = run(REPO, "--check", cache=WARM_CACHE)
    if result.returncode != 0:
        message = f"the repository's outputs must be current first:\n{result.stderr}"
        raise RuntimeError(message)


class TreeTestCase(unittest.TestCase):
    """A copy of the script's inputs and outputs in a temporary root."""

    def setUp(self) -> None:
        self.root = Path(self.enterContext(tempfile.TemporaryDirectory()))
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

    def assert_run(
        self,
        status: int,
        *in_stderr: str,
        args: tuple[str, ...] = ("--check",),
        **options: object,
    ) -> subprocess.CompletedProcess[str]:
        result = run(self.root, *args, **options)
        self.assertEqual(result.returncode, status, result.stderr)
        for text in in_stderr:
            self.assertIn(text, result.stderr)
        return result


class StalenessTest(TreeTestCase):
    def test_current_tree_passes(self) -> None:
        self.assert_run(0)

    def test_new_name_makes_subset_and_icons_stale(self) -> None:
        subset_before = (self.root / SUBSET).read_bytes()
        self.append_name("home")
        self.assert_run(1, str(SUBSET), str(ICONS_QML))
        # --check writes nothing.
        self.assertEqual((self.root / SUBSET).read_bytes(), subset_before)

    def test_removed_name_makes_subset_stale(self) -> None:
        names = self.root / NAMES
        names.write_text(
            names.read_text(encoding="utf-8").replace("\nsearch\n", "\n"),
            encoding="utf-8",
        )
        self.assert_run(1, str(SUBSET), str(ICONS_QML))

    def test_changed_subset_is_stale(self) -> None:
        subset = self.root / SUBSET
        subset.write_bytes(subset.read_bytes()[:-1])
        result = self.assert_run(1, str(SUBSET))
        self.assertNotIn(str(ICONS_QML), result.stderr)

    def test_hand_edited_icons_qml_is_stale(self) -> None:
        icons = self.root / ICONS_QML
        icons.write_text(
            icons.read_text(encoding="utf-8").replace("\\ue145", "\\ue146"),
            encoding="utf-8",
        )
        self.assert_run(1, str(ICONS_QML))

    def test_write_makes_a_stale_tree_current(self) -> None:
        self.append_name("home")
        self.assert_run(0, args=())
        self.assertIn(
            'readonly property string home: "',
            (self.root / ICONS_QML).read_text(encoding="utf-8"),
        )
        # Written through a temporary file, readable by all, nothing left over.
        self.assertEqual((self.root / ICONS_QML).stat().st_mode & 0o777, 0o644)
        self.assertEqual(list((self.root / DESIGN).glob(".Icons.qml.*")), [])
        self.assert_run(0)


class BadInputTest(TreeTestCase):
    def test_unknown_name(self) -> None:
        self.append_name("no_such_icon")
        self.assert_run(2, "'no_such_icon' is not a Material Symbols icon")

    def test_names_qml_rejects(self) -> None:
        # "delete" is an icon, but a JavaScript reserved word; "10k" starts
        # with a digit.
        self.append_name("delete")
        self.append_name("10k")
        self.assert_run(
            2, "'delete' is not a QML property name", "'10k' is not a QML property name"
        )

    def test_duplicate_name(self) -> None:
        self.append_name("search")
        self.assert_run(2, "'search' is listed twice")

    def test_changed_inter(self) -> None:
        inter = self.root / DESIGN / "fonts/Inter-Medium.ttf"
        inter.write_bytes(inter.read_bytes() + b"\0")
        self.assert_run(2, "Inter-Medium.ttf: SHA-256 differs")

    def test_unlisted_font(self) -> None:
        shutil.copyfile(self.root / SUBSET, self.root / DESIGN / "fonts/Extra.ttf")
        self.assert_run(2, "Extra.ttf: a font")

    def test_subset_name_that_is_a_path(self) -> None:
        sources = self.root / DESIGN / "fonts/SOURCES.txt"
        text = sources.read_text(encoding="utf-8")
        sources.write_text(
            text.replace(
                "subset = MaterialSymbolsRounded.ttf", "subset = ../Icons.ttf"
            ),
            encoding="utf-8",
        )
        self.assert_run(2, "subset must be a plain .ttf file name")


class OfflineTest(TreeTestCase):
    """The cache's failure modes, with no network: each must exit 2 or use only verified files."""

    def setUp(self) -> None:
        super().setUp()
        self.cache = Path(self.enterContext(tempfile.TemporaryDirectory()))
        self.pinned = self.cache / pinned_commit()
        shutil.copytree(WARM_CACHE / pinned_commit(), self.pinned)

    def test_warm_cache_needs_no_network(self) -> None:
        self.assert_run(0, cache=self.cache, offline=True)

    def test_cold_cache_offline_names_the_url(self) -> None:
        shutil.rmtree(self.pinned)
        result = self.assert_run(
            2,
            "cannot download https://raw.githubusercontent.com/",
            cache=self.cache,
            offline=True,
        )
        self.assertNotIn("Traceback", result.stderr)

    def test_tampered_cache_entry_is_not_used(self) -> None:
        (codepoints,) = self.pinned.glob("*.codepoints")
        codepoints.write_bytes(
            codepoints.read_bytes().replace(b"search ef7a", b"search e145")
        )
        # Re-fetched, so offline the run fails rather than use the file.
        self.assert_run(
            2,
            f"{codepoints}:",
            "downloading it again",
            "cannot download",
            cache=self.cache,
            offline=True,
        )

    def test_missing_notice_marker_needs_the_network(self) -> None:
        (self.pinned / "no-notice").unlink()
        self.assert_run(2, "cannot download", "LICENSE", cache=self.cache, offline=True)

    def test_unwritable_output(self) -> None:
        # An output that is a directory: the write fails with a message.
        icons = self.root / ICONS_QML
        icons.unlink()
        icons.mkdir()
        result = self.assert_run(
            2, f"cannot write {icons}", args=(), cache=self.cache, offline=True
        )
        self.assertNotIn("Traceback", result.stderr)

    @unittest.skipIf(os.geteuid() == 0, "root reads any file")
    def test_unreadable_cache_entry(self) -> None:
        (font,) = self.pinned.glob("*.ttf")
        font.chmod(0)
        self.addCleanup(font.chmod, 0o644)
        result = self.assert_run(
            2, f"cannot read {font}", cache=self.cache, offline=True
        )
        self.assertNotIn("Traceback", result.stderr)


class PinTest(unittest.TestCase):
    """The subset's bytes depend on fontTools' version: one pin, in every place."""

    def test_other_fonttools_version_is_refused(self) -> None:
        stub = Path(self.enterContext(tempfile.TemporaryDirectory()))
        package = stub / "fontTools"
        (package / "ttLib").mkdir(parents=True)
        (package / "__init__.py").write_text('version = "0.0.0"\n', encoding="utf-8")
        (package / "subset.py").write_text("", encoding="utf-8")
        (package / "ttLib/__init__.py").write_text(
            "TTFont = object\n", encoding="utf-8"
        )
        result = subprocess.run(
            [sys.executable, str(SCRIPT), "--check"],
            capture_output=True,
            text=True,
            check=False,
            env=os.environ | {"PYTHONPATH": str(stub)},
        )
        self.assertEqual(result.returncode, 2, result.stderr)
        self.assertIn(
            f"needs fontTools {SUBSET_ICONS['FONTTOOLS']}, found 0.0.0", result.stderr
        )

    def test_config_files_pin_the_scripts_fonttools(self) -> None:
        expected = SUBSET_ICONS["FONTTOOLS"]
        hooks = (REPO / ".pre-commit-config.yaml").read_text(encoding="utf-8")
        requirements = (REPO / "tools/dev/requirements.txt").read_text(encoding="utf-8")
        hook_pins = re.findall(r"fonttools==([0-9.]+)", hooks)
        self.assertEqual(
            len(hook_pins), 2, "the icon-font and icon-font-self-test hooks"
        )
        self.assertEqual(set(hook_pins), {expected})
        self.assertEqual(
            re.findall(r"^fonttools==([0-9.]+)", requirements, re.MULTILINE), [expected]
        )


if __name__ == "__main__":
    sys.exit(not unittest.main(argv=sys.argv[:1], exit=False).result.wasSuccessful())
