#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell
"""
Compile the sources and tests as macOS or Windows would.

    tools/dev/run.sh tools/check_platform_compile.py --as macos -p build/dev-qt [path ...]
    MOV_DEV_IMAGE=msvc tools/dev/run.sh tools/check_platform_compile.py --as windows
        --qt <Qt for Windows>/6.x.y/msvc2022_64 -p build/dev-qt [path ...]

Checks the syntax of every C++ file of a configured and built Linux tree (its
generated headers are needed), or of those among the files and directories named,
with Qt or without. Those without, the dev-libcxx and dev-msvc-xwin presets also
build and run.

- macos: Clang with libc++, after the global names of Apple's <MacTypes.h>
  (tools/dev/apple/MacTypes.h). Finds what libc++ lacks (std::from_chars of a
  floating-point number, say), what only libstdc++ allows, and names of ours that
  Apple's headers take. The libc++ here is older than Xcode's and has no constexpr
  std::variant: a file that needs one is named as not checked in full.
- windows: clang-cl with Microsoft's standard library, the Windows SDK and the
  headers of Qt for Windows. Finds iterators that are no pointers there, what
  Microsoft's library refuses, and macros of the Windows headers.

It compiles only: no linking, no tests, and no warnings, so none of MSVC's own
(C4459 and the like), nor what only Apple's or Microsoft's front end refuses.
"""

import argparse
import json
import os
import re
import shlex
import subprocess
import sys
import tempfile
from collections.abc import Callable
from concurrent.futures import ThreadPoolExecutor
from functools import partial
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
# Options of the file's own command that name its outputs, each with a value.
OUTPUT_OPTIONS = ("-o", "-MF", "-MT", "-MQ")
# GCC's options that Clang does not know, and -c: only the syntax is checked.
# What Clang says of a constexpr std::variant without one, and of a missing name.
NOT_LITERAL = re.compile(
    r"non-literal type|not a literal type|not an integral constant expression"
)
STD_LACKS = re.compile(r"in namespace 'std|call to deleted function|file not found")
DROPPED = re.compile(r"-c$|-MM?D$|-fmodules-ts$|-fmodule-mapper|-fdeps|-Werror$")


def options_of(command: list[str]) -> list[str]:
    """Return the options of a compile command after the compiler (and ccache)."""
    compiler = next(
        i for i, word in enumerate(command) if re.search(r"(g|clang)\+\+[-\d.]*$", word)
    )
    options = []
    words = iter(command[compiler + 1 :])
    for word in words:
        if word in OUTPUT_OPTIONS:
            next(words, None)
        elif not DROPPED.match(word):
            options.append(word)
    return options


def as_macos(options: list[str]) -> list[str]:
    compiler = ["clang++-libcxx", "-stdlib=libc++", "-fexperimental-library"]
    command = [*compiler, "-fsyntax-only", "-w", "-fno-color-diagnostics"]
    # Apple's names come with Qt's headers.
    if "-DQT_CORE_LIB" in options:
        command += ["-include", str(REPO / "tools/dev/apple/MacTypes.h")]
    return command + [
        word for word in options if not word.startswith("-fdiagnostics-color")
    ]


def zlib_for_windows(build: Path, target: Path) -> None:
    """Copy zlib's headers of the Linux build to target, without <unistd.h>."""
    for name in ("zlib.h", "zconf.h"):
        source = next(build.glob(f"vcpkg_installed/*/include/{name}"), None)
        if source:
            text = source.read_text(encoding="utf-8")
            text = text.replace("#define HAVE_UNISTD_H 1", "")
            (target / name).write_text(text, encoding="utf-8")


def as_windows(qt: Path, zlib: Path, options: list[str]) -> list[str]:
    """Translate the paths and definitions into a clang-cl command, with Windows' Qt."""
    xwin = Path(os.environ.get("XWIN_ROOT", "/opt/xwin"))
    system = [
        "crt/include",
        *(f"sdk/include/{part}" for part in ("ucrt", "um", "shared")),
    ]
    command = [
        "clang-cl",
        "--target=x86_64-pc-windows-msvc",
        "-fms-compatibility-version=19.44",
    ]
    command += [
        "/std:c++latest",
        "/permissive-",
        "/Zc:__cplusplus",
        "/EHsc",
        "/MD",
        "/utf-8",
        "/bigobj",
    ]
    command += [
        "/Zs",
        "/w",
        "-DWIN32",
        "-D_WINDOWS",
        "-DUNICODE",
        "-D_UNICODE",
        "-DWIN64",
        "-D_WIN64",
        f"/imsvc{zlib}",
    ]
    words = iter(options)
    for word in words:
        path = (
            next(words)
            if word == "-isystem"
            else word[2:]
            if word.startswith("-I")
            else None
        )
        if path is not None:
            path = re.sub(r"^.*/Qt/[\d.]+/gcc_64", lambda _: str(qt), path)
            path = path.replace("mkspecs/linux-g++", "mkspecs/win32-msvc")
            command += ["/imsvc" if word == "-isystem" else "/I", path]
        elif word.startswith("-D") and not word.startswith(("-D_GLIBCXX", "-D_LIBCPP")):
            command.append(word)
        elif word.endswith((".cpp", ".cc", ".cxx")):
            command.append(f"/Tp{word}")
    return command + [word for path in system for word in ("/imsvc", str(xwin / path))]


def check(translate: Callable[[list[str]], list[str]], entry: dict) -> str:
    """Return the errors of one file, empty if it compiles."""
    command = entry.get("arguments") or shlex.split(entry["command"])
    result = subprocess.run(
        translate(options_of(command)),
        cwd=entry["directory"],
        capture_output=True,
        text=True,
        check=False,
    )
    return (result.stderr or result.stdout) if result.returncode != 0 else ""


def is_older_library(errors: str) -> bool:
    """Whether the errors begin with a constexpr variant and nothing std lacks."""
    first = next((line for line in errors.splitlines() if "error:" in line), "")
    return bool(NOT_LITERAL.search(first)) and not STD_LACKS.search(errors)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument(
        "--as", dest="platform", choices=("macos", "windows"), required=True
    )
    parser.add_argument(
        "--qt", type=Path, help="Qt for Windows (its msvc2022_64 directory)"
    )
    parser.add_argument("-p", dest="build", type=Path, required=True)
    parser.add_argument("-j", dest="jobs", type=int, default=4)
    parser.add_argument("paths", nargs="*", default=["src", "tests", "tools"])
    arguments = parser.parse_args()
    if arguments.platform == "windows" and not (arguments.qt and arguments.qt.is_dir()):
        parser.error("--as windows needs --qt, a Qt for Windows to take the headers of")
    wanted = [(REPO / path).resolve() for path in arguments.paths]
    files = {}
    database = arguments.build / "compile_commands.json"
    for entry in json.loads(database.read_text(encoding="utf-8")):
        path = (Path(entry["directory"]) / entry["file"]).resolve()
        if any(path.is_relative_to(root) for root in wanted):
            files.setdefault(path, entry)
    if not files:
        parser.error(f"{database} has no file of {' '.join(arguments.paths)}")
    failed = 0
    macos = arguments.platform == "macos"
    with (
        tempfile.TemporaryDirectory() as zlib,
        ThreadPoolExecutor(arguments.jobs) as pool,
    ):
        zlib_for_windows(arguments.build, Path(zlib))
        translate = as_macos if macos else partial(as_windows, arguments.qt, Path(zlib))
        for path, errors in zip(
            files, pool.map(partial(check, translate), files.values()), strict=True
        ):
            if macos and is_older_library(errors):
                print(f"not checked in full: {path.relative_to(REPO)}", flush=True)
            elif errors:
                failed += 1
                print(f"--- {path.relative_to(REPO)}\n{errors}", flush=True)
    print(f"{len(files)} files, {failed} do not compile")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
