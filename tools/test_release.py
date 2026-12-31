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
SUMS = "SHA256SUMS.txt"
HEAD = subprocess.run(
    ["git", "-C", str(REPO), "rev-parse", "HEAD"],
    capture_output=True,
    text=True,
    check=True,
).stdout.strip()


def files_of(tag: str) -> list[str]:
    """Return the files of a tag's release, SHA256SUMS.txt last."""
    name = f"MetOceanViewer-{tag[1:]}"
    return [
        f"{name}-macos-arm64.dmg",
        f"{name}-windows-x64.exe",
        f"{name}-linux-x86_64.AppImage",
        f"{name}-linux-x86_64.ubuntu-sources.md",
        f"{name}-sources.tar.xz",
        SUMS,
    ]


def release(*, draft: bool, prerelease: bool, assets: tuple[str, ...] = ()) -> str:
    """Return what `gh release view --json` prints of a release."""
    return json.dumps(
        {
            "isDraft": draft,
            "isPrerelease": prerelease,
            "assets": [{"name": name} for name in assets],
        }
    )


# Answers `release view` from $FAKE_GH_VIEW (its output; empty: no release;
# "error": another failure) and the tag's commit from $FAKE_GH_COMMIT, and logs
# every other call to $FAKE_GH_LOG. A call with the argument $FAKE_GH_BROKEN fails.
FAKE_GH = f"""#!{sys.executable}
import json, os, sys
if sys.argv[1:3] == ["release", "view"]:
    view = os.environ["FAKE_GH_VIEW"]
    if view in ("", "error"):
        sys.exit("release not found" if view == "" else "HTTP 502")
    print(view)
elif sys.argv[1] == "api":
    if "/commits/tags/v" not in sys.argv[2] or not os.environ["FAKE_GH_COMMIT"]:
        sys.exit("HTTP 404")
    print(os.environ["FAKE_GH_COMMIT"])
else:
    with open(os.environ["FAKE_GH_LOG"], "a") as log:
        log.write(json.dumps(sys.argv[1:]) + "\\n")
    if os.environ["FAKE_GH_BROKEN"] in sys.argv:
        sys.exit("HTTP 500")
"""


class ReleaseTest(unittest.TestCase):
    def setUp(self) -> None:
        scratch = tempfile.TemporaryDirectory()
        self.addCleanup(scratch.cleanup)
        self.directory = Path(scratch.name)
        gh = self.directory / "gh"
        gh.write_text(FAKE_GH)
        gh.chmod(0o755)

    def run_tool(
        self, *arguments: str, view: str = "", commit: str = HEAD, broken: str = "none"
    ) -> subprocess.CompletedProcess:
        environment = dict(
            os.environ,
            PATH=f"{self.directory}{os.pathsep}{os.environ['PATH']}",
            FAKE_GH_VIEW=view,
            FAKE_GH_COMMIT=commit,
            FAKE_GH_BROKEN=broken,
            FAKE_GH_LOG=str(self.directory / "log"),
        )
        return subprocess.run(
            [sys.executable, str(REPO / "tools/release.py"), *arguments],
            env=environment,
            capture_output=True,
            text=True,
            check=False,
        )

    def publish(
        self, tag: str, files: list[str] | None = None, **gh: str
    ) -> tuple[int, list[list[str]], str]:
        """Return the exit status, the calls that change the release, and the errors."""
        log = self.directory / "log"
        log.unlink(missing_ok=True)
        names = files_of(tag) if files is None else files
        result = self.run_tool(
            "publish", tag, "--repo", "o/r", *[f"packages/{n}" for n in names], **gh
        )
        calls = log.read_text().splitlines() if log.exists() else []
        return result.returncode, [json.loads(call) for call in calls], result.stderr

    def assert_refused(self, result: tuple[int, list, str], *reasons: str) -> None:
        status, calls, errors = result
        self.assertEqual((status, calls), (1, []), errors)
        for reason in ("::error::", *reasons):
            self.assertIn(reason, errors)

    @staticmethod
    def uploads(tag: str, *flags: str) -> list[list[str]]:
        """Return the two calls that upload a release's files."""
        *files, sums = [f"packages/{name}" for name in files_of(tag)]
        end = [*flags, "--repo", "o/r"]
        return [
            ["release", "upload", tag, *files, *end],
            ["release", "upload", tag, sums, *end],
        ]

    def test_the_version_of_a_tag(self) -> None:
        numbers = project_version()
        for tag, version, prerelease in (
            (RELEASE, numbers, "none"),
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

    def test_without_a_tag_it_is_a_development_build_of_the_commit(self) -> None:
        prerelease = f"dev+{HEAD[:7]}"
        expected = (
            f"version={project_version()}-{prerelease}\nprerelease={prerelease}\n"
        )
        for arguments in (("version",), ("version", "")):
            with self.subTest(arguments=arguments):
                result = self.run_tool(*arguments)
                self.assertEqual((result.returncode, result.stdout), (0, expected))

    def test_other_tags_are_refused(self) -> None:
        for tag in (
            "v0.0.1",
            "v0.0.1-beta.1",
            project_version(),
            f"{RELEASE}-beta",
            f"{RELEASE}-beta.0",
            f"{RELEASE}-beta.01",
            f"{RELEASE}-beta.1.2",
            f"{RELEASE}-dev",
            f"{RELEASE}-dev.1",
            f"{RELEASE}-dev+{HEAD[:7]}",
            f"{RELEASE}-none",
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
                status, (create, *uploads), _ = self.publish(tag)
                self.assertEqual(status, 0)
                self.assertEqual(create[:3], ["release", "create", tag])
                self.assertIn("--draft", create)
                self.assertIn("--verify-tag", create)
                self.assertEqual("--prerelease" in create, is_prerelease)
                self.assertEqual(
                    create[create.index("--title") + 1], f"MetOceanViewer {tag[1:]}"
                )
                self.assertEqual(create[-2:], ["--repo", "o/r"])
                self.assertEqual(uploads, self.uploads(tag, "--clobber"))

    def test_the_drafts_notes_begin_with_the_first_start(self) -> None:
        _, (create, *_), _ = self.publish(RELEASE)
        # GitHub puts the given notes before the ones it generates.
        self.assertIn("--generate-notes", create)
        notes = Path(create[create.index("--notes-file") + 1])
        self.assertEqual(notes, REPO / "packaging/first-start.md")
        self.assertIn("Open Anyway", notes.read_text())

    def test_a_drafts_files_are_replaced(self) -> None:
        for assets in ((), (files_of(BETA)[0],)):
            with self.subTest(assets=assets):
                view = release(draft=True, prerelease=True, assets=assets)
                self.assertEqual(
                    self.publish(BETA, view=view)[:2],
                    (0, self.uploads(BETA, "--clobber")),
                )

    def test_a_draft_gets_the_mark_its_tag_asks_for(self) -> None:
        for tag, marked, flag in (
            (BETA, False, "--prerelease=true"),
            (RELEASE, True, "--prerelease=false"),
        ):
            with self.subTest(tag=tag):
                view = release(draft=True, prerelease=marked)
                edit = ["release", "edit", tag, flag, "--repo", "o/r"]
                self.assertEqual(
                    self.publish(tag, view=view)[:2],
                    (0, [edit, *self.uploads(tag, "--clobber")]),
                )

    def test_a_published_release_without_files_gets_them(self) -> None:
        for tag, marked in ((RELEASE, False), (BETA, True)):
            with self.subTest(tag=tag):
                view = release(draft=False, prerelease=marked)
                # Without --clobber: a file that came meanwhile is not replaced.
                self.assertEqual(
                    self.publish(tag, view=view)[:2], (0, self.uploads(tag))
                )

    def test_a_published_release_with_the_wrong_mark_is_refused(self) -> None:
        for tag, marked, advice in (
            (BETA, False, "tick 'Set as a pre-release'"),
            (RELEASE, True, "untick 'Set as a pre-release'"),
        ):
            with self.subTest(tag=tag):
                view = release(draft=False, prerelease=marked)
                self.assert_refused(self.publish(tag, view=view), advice)

    def test_a_published_release_with_files_is_left_alone(self) -> None:
        view = release(draft=False, prerelease=False, assets=("other.dmg",))
        self.assert_refused(self.publish(RELEASE, view=view), "already published")

    def test_an_error_is_not_taken_for_no_release(self) -> None:
        self.assert_refused(self.publish(RELEASE, view="error"), "HTTP 502")

    def test_files_that_are_not_the_tags_are_refused(self) -> None:
        files = files_of(BETA)
        self.assert_refused(self.publish(BETA, files[1:]), f"missing: {files[0]}")
        self.assert_refused(
            self.publish(BETA, [*files, "notes.txt"]), "not of this release: notes.txt"
        )
        # The packages of another version.
        self.assert_refused(
            self.publish(BETA, files_of(RELEASE)),
            f"missing: {files[0]}",
            f"not of this release: {files_of(RELEASE)[0]}",
        )
        # A development build's are no release's.
        development = files_of(f"{RELEASE}-dev+{HEAD[:7]}")
        self.assert_refused(
            self.publish(RELEASE, development), f"not of this release: {development[0]}"
        )

    def test_a_tag_that_moved_is_refused(self) -> None:
        self.assert_refused(self.publish(BETA, commit="0" * 40), "0" * 40, HEAD)
        self.assert_refused(self.publish(BETA, commit=""), "HTTP 404")

    def test_a_broken_upload_says_how_to_go_on(self) -> None:
        first = f"packages/{files_of(BETA)[0]}"
        for view, broken, calls, advice in (
            ("", "create", 1, "run this job again"),
            ("", first, 2, "run this job again"),
            ("", f"packages/{SUMS}", 3, "run this job again"),
            (release(draft=True, prerelease=True), first, 1, "run this job again"),
            (
                release(draft=False, prerelease=True),
                first,
                1,
                "delete the files it has on its page, then run this job again",
            ),
        ):
            with self.subTest(view=view, broken=broken):
                status, made, errors = self.publish(BETA, view=view, broken=broken)
                self.assertEqual((status, len(made)), (1, calls), errors)
                self.assertIn("::error::", errors)
                self.assertIn(advice, errors)

    def test_the_readme_has_the_same_first_start(self) -> None:
        text = (REPO / "packaging/first-start.md").read_text()
        self.assertIn(text, (REPO / "README.md").read_text())


if __name__ == "__main__":
    sys.exit(
        unittest.main(argv=sys.argv[:1], exit=False).result.wasSuccessful() is False
    )
