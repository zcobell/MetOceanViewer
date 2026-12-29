#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell
"""
What the package workflow (.github/workflows/package.yml) does with a release tag.

    python3 tools/release.py version [<tag>]

checks that the tag is v<project(VERSION)>, or that and -alpha.<n>, -beta.<n> or
-rc.<n>, and prints two lines for $GITHUB_OUTPUT:

    version=5.0.0-beta.1       what the packages say (MOV_VERSION in CMake)
    prerelease=beta.1          MOV_PRERELEASE, empty for a release

Without a tag (a manual run) they are project(VERSION) and empty.

    python3 tools/release.py publish <tag> --repo <owner/name> <file>...

puts the files on the tag's GitHub Release, with the gh command:

    no release                 makes a draft, whose notes are packaging/first-start.md
                               and GitHub's generated ones; a pre-release if the tag is
    a draft                    replaces its files
    published, without files   adds the files and changes nothing else
    published, with files      refuses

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

FIRST_START = Path(__file__).resolve().parent.parent / "packaging/first-start.md"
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
    prerelease = prerelease_of(tag) if tag else ""
    version = project_version() + (f"-{prerelease}" if prerelease else "")
    print(f"version={version}\nprerelease={prerelease}")


def published_state(tag: str, repo: str) -> dict | None:
    """Return the release's isDraft and assets, None if there is no release."""
    view = subprocess.run(
        ["gh", "release", "view", tag, "--repo", repo, "--json", "isDraft,assets"],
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


def publish(tag: str, repo: str, files: list[str]) -> None:
    prerelease = prerelease_of(tag)
    release = published_state(tag, repo)
    if release is None:
        command = [
            "create", tag, *files, "--draft", "--verify-tag",
            "--title", f"MetOceanViewer {tag.removeprefix('v')}",
            "--notes-file", str(FIRST_START), "--generate-notes",
        ]  # fmt: skip
        if prerelease:
            command.append("--prerelease")
    elif release["isDraft"]:
        command = ["upload", tag, *files, "--clobber"]
    elif not release["assets"]:
        command = ["upload", tag, *files]
    else:
        fail(f"release {tag} is already published with files; refusing to change them")
    result = subprocess.run(["gh", "release", *command, "--repo", repo], check=False)
    if result.returncode != 0:
        sys.exit(result.returncode)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[1])
    commands = parser.add_subparsers(dest="command", required=True)
    version = commands.add_parser("version")
    version.add_argument("tag", nargs="?", default="")
    release = commands.add_parser("publish")
    release.add_argument("tag")
    release.add_argument("--repo", required=True)
    release.add_argument("files", nargs="+")
    args = parser.parse_args()
    if args.command == "version":
        print_version(args.tag)
    else:
        publish(args.tag, args.repo, args.files)


if __name__ == "__main__":
    main()
