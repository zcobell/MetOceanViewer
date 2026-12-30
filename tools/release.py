#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell
"""
What the package workflow (.github/workflows/package.yml) does with a release tag.

    python3 tools/release.py version [<tag>]

checks that the tag is v<project(VERSION)>, or that and -alpha.<n>, -beta.<n> or
-rc.<n>, and prints two lines for $GITHUB_OUTPUT:

    version=5.0.0-beta.1       what the packages say (MOV_VERSION in CMake)
    prerelease=beta.1          MOV_PRERELEASE, "none" for a release

Without a tag (a push to a branch, a manual run) it is a development build of the
commit that is checked out: 5.0.0-dev+abc1234 and dev+abc1234.

    python3 tools/release.py publish <tag> --repo <owner/name> <file>...

puts the files on the tag's GitHub Release, with the gh command:

    no release                 makes a draft, whose notes are packaging/first-start.md
                               and GitHub's generated ones; a pre-release if the tag is
    a draft                    replaces its files, and marks it a pre-release or not
                               as the tag asks
    published, without files   adds the files and changes nothing else; refuses if it is
                               marked otherwise than the tag asks
    published, with files      refuses

The files must be those of the tag's version, all of them (files_of), and the tag on GitHub
must still name the commit they were built from: a rerun of an old run would otherwise put old
files on a tag that moved. SHA256SUMS.txt goes up last, so a release that has it is whole.

tools/test_release.py tests both, with a gh of its own.
"""

import argparse
import json
import re
import subprocess
import sys
from pathlib import Path
from typing import NoReturn

from source_archive import project_version

REPO = Path(__file__).resolve().parent.parent
FIRST_START = REPO / "packaging/first-start.md"
CHECKSUMS = "SHA256SUMS.txt"
# The pre-releases cmake/Version.cmake and mov::core::parse_version take.
TAG = re.compile(r"v([0-9]+\.[0-9]+\.[0-9]+)(?:-((?:alpha|beta|rc)\.[1-9][0-9]{0,8}))?")


def fail(message: str) -> NoReturn:
    print(f"::error::{message}", file=sys.stderr)
    sys.exit(1)


def prerelease_of(tag: str) -> str:
    """Return the pre-release `tag` names, "" for a release; fail on any other tag."""
    match = TAG.fullmatch(tag)
    if not match or match.group(1) != project_version():
        fail(
            f"tag {tag} is not v{project_version()}, project(VERSION) in CMakeLists.txt, "
            "nor that with -alpha.<n>, -beta.<n> or -rc.<n>"
        )
    return match.group(2) or ""


def print_version(tag: str) -> None:
    prerelease = prerelease_of(tag) if tag else f"dev+{checked_out_commit()[:7]}"
    version = project_version() + (f"-{prerelease}" if prerelease else "")
    print(f"version={version}\nprerelease={prerelease or 'none'}")


def files_of(version: str) -> set[str]:
    """Return the names of the files a release of `version` has."""
    packages = (
        "macos-arm64.dmg",
        "windows-x64.exe",
        "linux-x86_64.AppImage",
        "linux-x86_64.ubuntu-sources.md",
        "sources.tar.xz",
    )
    return {CHECKSUMS, *(f"MetOceanViewer-{version}-{end}" for end in packages)}


def check_files(tag: str, files: list[Path]) -> None:
    """Fail unless `files` are exactly the files of the tag's release."""
    expected = files_of(tag.removeprefix("v"))
    given = {file.name for file in files}
    problems = [f"missing: {name}" for name in sorted(expected - given)]
    problems += [f"not of this release: {name}" for name in sorted(given - expected)]
    if problems:
        fail(f"the files are not those of {tag}: {'; '.join(problems)}")


def output_of(*command: str) -> str:
    result = subprocess.run(command, capture_output=True, text=True, check=False)
    if result.returncode != 0:
        fail(f"{' '.join(command)} failed: {result.stderr.strip()}")
    return result.stdout.strip()


def checked_out_commit() -> str:
    return output_of("git", "-C", str(REPO), "rev-parse", "HEAD")


def check_commit(tag: str, repo: str) -> None:
    """Fail unless the tag on GitHub names the commit that is checked out."""
    built = checked_out_commit()
    # The commit, for an annotated tag too.
    tagged = output_of("gh", "api", f"repos/{repo}/commits/tags/{tag}", "--jq", ".sha")
    if tagged != built:
        fail(
            f"{tag} is now at {tagged}, but these files are of {built}: "
            "use the run of the tag as it is now"
        )


def state_of_release(tag: str, repo: str) -> dict | None:
    """Return isDraft, isPrerelease and assets of the release, None if there is none."""
    fields = "isDraft,isPrerelease,assets"
    view = subprocess.run(
        ["gh", "release", "view", tag, "--repo", repo, "--json", fields],
        capture_output=True,
        text=True,
        check=False,
    )
    if view.returncode == 0:
        return json.loads(view.stdout)
    # Any other failure (the network, the token) must not pass for "none".
    if "release not found" not in view.stderr:
        fail(f"gh release view {tag} failed: {view.stderr.strip()}")
    return None


def check_published(tag: str, release: dict, *, prerelease: bool) -> None:
    """Fail unless the published release may get the files."""
    if release["assets"]:
        fail(f"release {tag} is already published with files; refusing to change them")
    if release["isPrerelease"] != prerelease:
        fail(
            f"release {tag} is published with the wrong mark: edit it on its page, "
            f"{'tick' if prerelease else 'untick'} 'Set as a pre-release', "
            "then run this job again"
        )


def publish(tag: str, repo: str, files: list[Path]) -> None:
    prerelease = bool(prerelease_of(tag))
    check_files(tag, files)
    check_commit(tag, repo)
    release = state_of_release(tag, repo)
    is_draft = release is None or release["isDraft"]
    if not is_draft:
        check_published(tag, release, prerelease=prerelease)
    how_to_go_on = (
        "nothing is public yet: run this job again, which replaces a draft's files"
        if is_draft
        else "the release is published and may have some of its files: "
        "delete the files it has on its page, then run this job again"
    )

    def change(command: str, *arguments: str) -> None:
        call = ["gh", "release", command, tag, *arguments, "--repo", repo]
        if subprocess.run(call, check=False).returncode != 0:
            fail(f"gh release {command} {tag} failed; {how_to_go_on}")

    if release is None:
        change(
            "create", "--draft", "--verify-tag",
            "--title", f"MetOceanViewer {tag.removeprefix('v')}",
            "--notes-file", str(FIRST_START), "--generate-notes",
            *(["--prerelease"] if prerelease else []),
        )  # fmt: skip
    elif release["isPrerelease"] != prerelease:
        change("edit", f"--prerelease={str(prerelease).lower()}")
    clobber = ["--clobber"] if is_draft else []
    change("upload", *[str(f) for f in files if f.name != CHECKSUMS], *clobber)
    change("upload", *[str(f) for f in files if f.name == CHECKSUMS], *clobber)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[1])
    commands = parser.add_subparsers(dest="command", required=True)
    version = commands.add_parser("version")
    version.add_argument("tag", nargs="?", default="")
    release = commands.add_parser("publish")
    release.add_argument("tag")
    release.add_argument("--repo", required=True)
    release.add_argument("files", nargs="+", type=Path)
    args = parser.parse_args()
    if args.command == "version":
        print_version(args.tag)
    else:
        publish(args.tag, args.repo, args.files)


if __name__ == "__main__":
    main()
