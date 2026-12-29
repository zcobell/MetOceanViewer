#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell
"""
Self-test for tools/release.py, with a gh that only records what it is asked.

    python tools/test_release.py
"""

import json
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

from source_archive import project_version

REPO = Path(__file__).resolve().parent.parent
RELEASE = f"v{project_version()}"
BETA = f"{RELEASE}-beta.1"

# Answers `release view` from $FAKE_GH_VIEW (its output; empty: no release;
# "error": another failure) and logs every other call to $FAKE_GH_LOG.
FAKE_GH = f"""#!{sys.executable}
import json, os, sys
if sys.argv[1:3] == ["release", "view"]:
    view = os.environ["FAKE_GH_VIEW"]
    if view in ("", "error"):
        sys.exit("release not found" if view == "" else "HTTP 502")
    print(view)
else:
    with open(os.environ["FAKE_GH_LOG"], "a") as log:
        log.write(json.dumps(sys.argv[1:]) + "\\n")
"""


class ReleaseTest(unittest.TestCase):
    def setUp(self) -> None:
        scratch = tempfile.TemporaryDirectory()
        self.addCleanup(scratch.cleanup)
        self.directory = Path(scratch.name)
        gh = self.directory / "gh"
        gh.write_text(FAKE_GH)
        gh.chmod(0o755)

    def run_tool(self, *arguments: str, view: str = "") -> subprocess.CompletedProcess:
        environment = dict(
            os.environ,
            PATH=f"{self.directory}{os.pathsep}{os.environ['PATH']}",
            FAKE_GH_VIEW=view,
            FAKE_GH_LOG=str(self.directory / "log"),
        )
        return subprocess.run(
            [sys.executable, str(REPO / "tools/release.py"), *arguments],
            env=environment,
            capture_output=True,
            text=True,
            check=False,
        )

    def publish(self, tag: str, view: str) -> tuple[int, list[list[str]]]:
        """Return the tool's exit status, and the calls that change the release."""
        result = self.run_tool(
            "publish", tag, "--repo", "o/r", "a.dmg", "b.exe", view=view
        )
        log = self.directory / "log"
        calls = log.read_text().splitlines() if log.exists() else []
        return result.returncode, [json.loads(call) for call in calls]

    def test_the_version_of_a_tag(self) -> None:
        numbers = project_version()
        for tag, version, prerelease in (
            ("", numbers, ""),
            (RELEASE, numbers, ""),
            (BETA, f"{numbers}-beta.1", "beta.1"),
            (f"{RELEASE}-alpha.10", f"{numbers}-alpha.10", "alpha.10"),
            (f"{RELEASE}-rc.2", f"{numbers}-rc.2", "rc.2"),
        ):
            with self.subTest(tag=tag):
                result = self.run_tool("version", tag)
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertEqual(
                    result.stdout, f"version={version}\nprerelease={prerelease}\n"
                )

    def test_other_tags_are_refused(self) -> None:
        for tag in (
            "v0.0.1",
            "v0.0.1-beta.1",
            project_version(),
            f"{RELEASE}-beta",
            f"{RELEASE}-beta.0",
            f"{RELEASE}-beta.01",
            f"{RELEASE}-beta.1.2",
            f"{RELEASE}-dev.1",
            f"{RELEASE}-beta.1\n",
            f"{RELEASE}.1",
        ):
            for command in (("version", tag), ("publish", tag, "--repo", "o/r", "f")):
                with self.subTest(tag=tag, command=command[0]):
                    result = self.run_tool(*command)
                    self.assertEqual(result.returncode, 1)
                    self.assertEqual(result.stdout, "")
                    self.assertIn("::error::tag", result.stderr)
        self.assertFalse((self.directory / "log").exists())

    def test_no_release_makes_a_draft(self) -> None:
        for tag, is_prerelease in ((RELEASE, False), (BETA, True)):
            with self.subTest(tag=tag):
                (self.directory / "log").unlink(missing_ok=True)
                status, calls = self.publish(tag, view="")
                self.assertEqual(status, 0)
                (call,) = calls
                self.assertEqual(call[:5], ["release", "create", tag, "a.dmg", "b.exe"])
                self.assertIn("--draft", call)
                self.assertIn("--verify-tag", call)
                self.assertEqual("--prerelease" in call, is_prerelease)
                self.assertEqual(
                    call[call.index("--title") + 1], f"MetOceanViewer {tag[1:]}"
                )
                self.assertEqual(call[-2:], ["--repo", "o/r"])

    def test_the_drafts_notes_begin_with_the_first_start(self) -> None:
        _, ((*call,),) = self.publish(RELEASE, view="")
        # GitHub puts the given notes before the ones it generates.
        self.assertIn("--generate-notes", call)
        notes = Path(call[call.index("--notes-file") + 1])
        self.assertEqual(notes, REPO / "packaging/first-start.md")
        self.assertIn("Open Anyway", notes.read_text())

    def test_a_drafts_files_are_replaced(self) -> None:
        for assets in ([], [{"name": "a.dmg"}]):
            with self.subTest(assets=assets):
                (self.directory / "log").unlink(missing_ok=True)
                view = json.dumps({"isDraft": True, "assets": assets})
                self.assertEqual(
                    self.publish(BETA, view),
                    (0, [["release", "upload", BETA, "a.dmg", "b.exe", "--clobber",
                          "--repo", "o/r"]]),
                )  # fmt: skip

    def test_a_published_release_without_files_gets_them(self) -> None:
        view = json.dumps({"isDraft": False, "assets": []})
        # Without --clobber: a file that came meanwhile is not replaced.
        self.assertEqual(
            self.publish(RELEASE, view),
            (0, [["release", "upload", RELEASE, "a.dmg", "b.exe", "--repo", "o/r"]]),
        )

    def test_a_published_release_with_files_is_left_alone(self) -> None:
        view = json.dumps({"isDraft": False, "assets": [{"name": "other.zip"}]})
        self.assertEqual(self.publish(RELEASE, view), (1, []))

    def test_an_error_is_not_taken_for_no_release(self) -> None:
        self.assertEqual(self.publish(RELEASE, view="error"), (1, []))

    def test_the_readme_has_the_same_first_start(self) -> None:
        text = (REPO / "packaging/first-start.md").read_text()
        self.assertIn(text, (REPO / "README.md").read_text())


if __name__ == "__main__":
    sys.exit(
        unittest.main(argv=sys.argv[:1], exit=False).result.wasSuccessful() is False
    )
