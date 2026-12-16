#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell
"""
Subset the Material Symbols Rounded icon font to the icons the QML uses.

    tools/dev/run.sh python3 tools/subset_icons.py          # write the outputs
    tools/dev/run.sh python3 tools/subset_icons.py --check  # verify they are current

Inputs (docs/gui-design.md §6.3, §7):

    src/ui/qml/design/icons.txt          the icon names, one per line
    src/ui/qml/design/fonts/SOURCES.txt  the upstream pins: commit, paths, SHA-256

Outputs (committed; rerun after editing an input):

    src/ui/qml/design/fonts/MaterialSymbolsRounded.ttf  the subset, with the
        FILL, GRAD, opsz and wght axes and the filled glyphs FILL 1 selects
    src/ui/qml/design/Icons.qml          the Icons singleton: name -> codepoint
    packaging/licenses/fonts/MaterialSymbols-Apache-2.0.txt
        the notice: what was changed and from which commit (Apache-2.0 §4(b)),
        then upstream's LICENSE

Both modes also verify the vendored Inter files and the Inter license text
against [inter] in SOURCES.txt, and that the fonts directory holds no font
SOURCES.txt does not list.

The upstream font (about 15 MB), its .codepoints file and LICENSE are
downloaded once from the pinned commit into a cache ($MOV_FONT_CACHE, by
default ~/.cache/metoceanviewer/upstream-fonts) and verified by SHA-256; a
download also fails if upstream has gained a NOTICE file (Apache-2.0 §4(d)).
The subset is byte-reproducible for one fontTools version: the pin in
tools/dev/requirements.txt and the icon-font hook's additional_dependencies in
.pre-commit-config.yaml, which must stay equal.

Exit status: 0 current (or written), 1 stale (--check), 2 bad input, a
checksum mismatch or a failed download.
"""

import argparse
import configparser
import hashlib
import io
import os
import re
import sys
import tempfile
import urllib.error
import urllib.parse
import urllib.request
from dataclasses import dataclass
from pathlib import Path

from fontTools import subset
from fontTools.ttLib import TTFont

REPO = Path(__file__).resolve().parent.parent
# Paths relative to the repository root (--root).
NAMES = Path("src/ui/qml/design/icons.txt")
FONTS = Path("src/ui/qml/design/fonts")
SOURCES = FONTS / "SOURCES.txt"
ICONS_QML = Path("src/ui/qml/design/Icons.qml")
INTER_NOTICE = Path("packaging/licenses/fonts/Inter-OFL-1.1.txt")
ICON_NOTICE = Path("packaging/licenses/fonts/MaterialSymbols-Apache-2.0.txt")

# The axes the subset must keep (gui-design §7), in fvar order.
AXES = ("FILL", "GRAD", "opsz", "wght")
# FILL 1 swaps in the filled glyphs through rclt's FeatureVariations; rlig
# (ligatures from icon names) is dropped, as the QML addresses codepoints.
LAYOUT_FEATURES = ["rclt"]
# Upstream files are a few MB; anything far larger is not what was pinned.
MAX_DOWNLOAD = 64 * 1024 * 1024
TIMEOUT_SECONDS = 60
RAW_HOST = "https://raw.githubusercontent.com/google/material-design-icons"
# Words QML does not accept as a property name (ECMAScript reserved words and
# QML's own keywords).
RESERVED = frozenset({
    "break", "case", "catch", "class", "const", "continue", "debugger",
    "default", "delete", "do", "else", "enum", "export", "extends", "false",
    "finally", "for", "function", "if", "import", "in", "instanceof", "new",
    "null", "return", "super", "switch", "this", "throw", "true", "try",
    "typeof", "var", "void", "while", "with", "yield", "let", "static",
    "implements", "interface", "package", "private", "protected", "public",
    "await", "as", "alias", "property", "readonly", "required", "signal",
    "component", "pragma", "on",
})  # fmt: skip
QML_NAME = re.compile(r"[a-z][a-z0-9_]*")


class Failure(Exception):
    """Bad input, a checksum mismatch or a failed download: exit status 2."""


@dataclass(frozen=True)
class Upstream:
    """The [material-symbols-rounded] pins of SOURCES.txt."""

    commit: str
    font: str
    font_sha256: str
    codepoints: str
    codepoints_sha256: str
    license_file: str
    license_sha256: str
    subset: str


def sha256(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def read_sources(root: Path) -> configparser.ConfigParser:
    parser = configparser.ConfigParser(interpolation=None)
    parser.optionxform = str  # file names keep their case
    try:
        text = (root / SOURCES).read_text(encoding="utf-8")
        parser.read_string(text, source=str(SOURCES))
    except (OSError, configparser.Error) as error:
        message = f"{SOURCES}: {error}"
        raise Failure(message) from error
    for section in ("inter", "material-symbols-rounded"):
        if not parser.has_section(section):
            message = f"{SOURCES}: no [{section}] section"
            raise Failure(message)
    return parser


def upstream_pins(sources: configparser.ConfigParser) -> Upstream:
    section = sources["material-symbols-rounded"]
    try:
        upstream = Upstream(**{key: section[key] for key in Upstream.__annotations__})
    except KeyError as error:
        message = f"{SOURCES}: [material-symbols-rounded] lacks {error}"
        raise Failure(message) from error
    if not re.fullmatch(r"[0-9a-f]{40}", upstream.commit):
        message = (
            f"{SOURCES}: commit must be a full 40-digit SHA-1, not {upstream.commit!r}"
        )
        raise Failure(message)
    return upstream


def verify_inter(root: Path, sources: configparser.ConfigParser) -> None:
    """Check the Inter files and license text against their pins, and that no font is unlisted."""
    inter = sources["inter"]
    pinned = {name: digest for name, digest in inter.items() if name.endswith(".ttf")}
    problems = []
    for name, digest in pinned.items():
        path = root / FONTS / name
        if not path.is_file():
            problems.append(f"{FONTS / name}: missing")
        elif sha256(path.read_bytes()) != digest:
            problems.append(f"{FONTS / name}: SHA-256 differs from {SOURCES}")
    listed = pinned.keys() | {upstream_pins(sources).subset}  # the subset: an output
    problems.extend(
        f"{FONTS / path.name}: a font {SOURCES} does not list"
        for path in sorted((root / FONTS).iterdir())
        if path.suffix.lower() in {".ttf", ".otf", ".woff", ".woff2"}
        and path.name not in listed
    )
    notice = root / INTER_NOTICE
    if not notice.is_file() or sha256(notice.read_bytes()) != inter.get(
        "license_sha256"
    ):
        problems.append(
            f"{INTER_NOTICE}: missing, or not the license_sha256 of [inter]"
        )
    if problems:
        raise Failure("\n".join(problems))


def cache_dir(arg: str | None) -> Path:
    if arg:
        return Path(arg)
    if env := os.environ.get("MOV_FONT_CACHE"):
        return Path(env)
    base = os.environ.get("XDG_CACHE_HOME") or Path.home() / ".cache"
    return Path(base) / "metoceanviewer/upstream-fonts"


def raw_url(commit: str, path: str) -> str:
    return f"{RAW_HOST}/{commit}/{urllib.parse.quote(path)}"


def download(url: str) -> bytes:
    request = urllib.request.Request(
        url, headers={"User-Agent": "metoceanviewer-tools"}
    )
    with urllib.request.urlopen(request, timeout=TIMEOUT_SECONDS) as response:
        data = response.read(MAX_DOWNLOAD + 1)
    if len(data) > MAX_DOWNLOAD:
        message = f"{url}: larger than {MAX_DOWNLOAD} bytes"
        raise Failure(message)
    return data


def exists_upstream(url: str) -> bool:
    try:
        download(url)
    except urllib.error.HTTPError as error:
        if error.code == 404:
            return False
        raise
    return True


def check_no_notice(cache: Path, upstream: Upstream) -> None:
    """
    Check that upstream has no NOTICE file (Apache-2.0 §4(d): one would have to ship).

    Checked once per pinned commit; the cache remembers the answer.
    """
    checked = cache / upstream.commit / "no-notice"
    if checked.is_file():
        return
    candidates = ("NOTICE", f"{Path(upstream.font).parent.as_posix()}/NOTICE")
    try:
        found = [
            path
            for path in candidates
            if exists_upstream(raw_url(upstream.commit, path))
        ]
    except (OSError, urllib.error.URLError) as error:
        message = f"cannot look for upstream NOTICE files: {error}"
        raise Failure(message) from error
    if found:
        message = f"upstream has a NOTICE file ({', '.join(found)}): ship it beside the license (Apache-2.0 §4(d)) and update this script"
        raise Failure(message)
    write_atomically(checked, b"")


def write_atomically(path: Path, data: bytes) -> None:
    """Write data to path through a temporary file, so no reader sees half of it."""
    path.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.NamedTemporaryFile(dir=path.parent, delete=False) as temporary:
        try:
            temporary.write(data)
        except BaseException:
            temporary.close()
            Path(temporary.name).unlink()
            raise
    Path(temporary.name).replace(path)


def fetch(cache: Path, upstream: Upstream, path: str, digest: str) -> bytes:
    """Return the upstream file at the pinned commit, from the cache or downloaded, verified."""
    cached = cache / upstream.commit / Path(path).name
    if cached.is_file():
        data = cached.read_bytes()
        if sha256(data) == digest:
            return data
    url = raw_url(upstream.commit, path)
    print(f"downloading {url}", file=sys.stderr)
    try:
        data = download(url)
    except (OSError, urllib.error.URLError) as error:
        message = f"cannot download {url}: {error} (needed once per pinned commit; cached in {cache})"
        raise Failure(message) from error
    if sha256(data) != digest:
        message = f"{url}: SHA-256 {sha256(data)}, but {SOURCES} pins {digest}"
        raise Failure(message)
    write_atomically(cached, data)
    return data


def parse_codepoints(text: str) -> dict[str, int]:
    """Parse upstream's .codepoints file: 'name hex' per line."""
    codepoints: dict[str, int] = {}
    for number, line in enumerate(text.splitlines(), start=1):
        fields = line.split()
        if not fields:
            continue
        try:
            name, value = fields
            codepoint = int(value, 16)
        except ValueError as error:
            message = f"codepoints file, line {number}: {line!r} is not 'name hex'"
            raise Failure(message) from error
        if not 0 <= codepoint <= 0x10FFFF or 0xD800 <= codepoint <= 0xDFFF:
            message = (
                f"codepoints file, line {number}: {value} is not a Unicode scalar value"
            )
            raise Failure(message)
        if codepoints.setdefault(name, codepoint) != codepoint:
            message = f"codepoints file, line {number}: {name} has two codepoints"
            raise Failure(message)
    return codepoints


def read_names(root: Path, codepoints: dict[str, int]) -> dict[str, int]:
    """Read icons.txt: the names, each a QML property name known upstream, sorted."""
    try:
        lines = (root / NAMES).read_text(encoding="utf-8").splitlines()
    except OSError as error:
        message = f"{NAMES}: {error}"
        raise Failure(message) from error
    names: dict[str, int] = {}
    problems = []
    for number, line in enumerate(lines, start=1):
        name = line.split("#", 1)[0].strip()
        where = f"{NAMES}:{number}: {name!r}"
        if not name:
            continue
        if not QML_NAME.fullmatch(name) or name in RESERVED:
            problems.append(f"{where} is not a QML property name")
        elif name not in codepoints:
            problems.append(
                f"{where} is not a Material Symbols icon at the pinned commit"
            )
        elif name in names:
            problems.append(f"{where} is listed twice")
        else:
            names[name] = codepoints[name]
    if not names and not problems:
        problems.append(f"{NAMES}: no icon names")
    if problems:
        raise Failure("\n".join(problems))
    return dict(sorted(names.items()))


def family_name(font: TTFont) -> str:
    name = font["name"]
    family = name.getDebugName(16) or name.getDebugName(1)
    if not family:
        message = "the upstream font has no family name"
        raise Failure(message)
    return family


def make_subset(
    font_data: bytes, names: dict[str, int], upstream: Upstream
) -> tuple[bytes, str]:
    """Return the subset font's bytes and its family name."""
    # pyftsubset's own steps, with its defaults but for the layout features.
    options = subset.Options()
    options.layout_features = LAYOUT_FEATURES
    font = subset.load_font(io.BytesIO(font_data), options, dontLoadGlyphNames=True)
    subsetter = subset.Subsetter(options)
    subsetter.populate(unicodes=names.values())
    subsetter.subset(font)
    axes = tuple(axis.axisTag for axis in font["fvar"].axes)
    if axes != AXES:
        message = f"the subset's axes are {axes}, not {AXES}"
        raise Failure(message)
    missing = sorted(name for name, cp in names.items() if cp not in font.getBestCmap())
    if missing:
        message = f"the upstream font lacks the glyphs of {', '.join(missing)}"
        raise Failure(message)
    # Apache-2.0 §4(b): the modified file says it was modified.
    font["name"].setName(
        f"Subset of {family_name(font)} from google/material-design-icons "
        f"{upstream.commit}, made by MetOceanViewer's tools/subset_icons.py",
        10,  # description
        3,
        1,
        0x409,  # Windows, Unicode BMP, English (US)
    )
    out = io.BytesIO()
    subset.save_font(font, out, options)
    return out.getvalue(), family_name(font)


def qml_string(codepoint: int) -> str:
    """Return a QML string literal of one character, escaped as UTF-16 code units."""
    units = chr(codepoint).encode("utf-16-be")
    return (
        '"'
        + "".join(
            f"\\u{units[i]:02x}{units[i + 1]:02x}" for i in range(0, len(units), 2)
        )
        + '"'
    )


def icons_qml(names: dict[str, int], family: str) -> bytes:
    # No comment line may start with "qmllint": qmllint reads it as a directive.
    properties = "\n".join(
        f"    readonly property string {name}: {qml_string(cp)}"
        for name, cp in names.items()
    )
    return f"""\
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Generated by tools/subset_icons.py from icons.txt; do not edit. The
// Material Symbols Rounded codepoints of the icons the QML uses
// (docs/gui-design.md §6.3): the bundled font is subset to exactly these, and
// the QML lint rejects a name not listed here.
pragma Singleton

import QtQml

QtObject {{
    readonly property string fontFamily: "{family}"

{properties}
}}
""".encode()


def icon_notice(upstream: Upstream, font_data: bytes, license_text: bytes) -> bytes:
    copyright_line = TTFont(io.BytesIO(font_data), lazy=True)["name"].getDebugName(0)
    return (
        f"""\
Material Symbols Rounded, the icon font of MetOceanViewer

MetOceanViewer contains a modified version of
{upstream.font}
from https://github.com/google/material-design-icons at commit
{upstream.commit}.
The modification: tools/subset_icons.py, in MetOceanViewer's source, subsets
the font to the icons the application uses, keeping its FILL, GRAD, opsz and
wght axes, and adds a description to its name table.

{copyright_line}
Licensed under the Apache License, Version 2.0, reproduced below from the
LICENSE file of that commit. The repository has no NOTICE file.

------------------------------------------------------------------------------

""".encode()
        + license_text
    )


def outputs(root: Path, cache: Path) -> dict[Path, bytes]:
    sources = read_sources(root)
    verify_inter(root, sources)
    upstream = upstream_pins(sources)
    font_data = fetch(cache, upstream, upstream.font, upstream.font_sha256)
    codepoints_data = fetch(
        cache, upstream, upstream.codepoints, upstream.codepoints_sha256
    )
    license_data = fetch(
        cache, upstream, upstream.license_file, upstream.license_sha256
    )
    check_no_notice(cache, upstream)
    names = read_names(root, parse_codepoints(codepoints_data.decode("utf-8")))
    subset_data, family = make_subset(font_data, names, upstream)
    return {
        FONTS / upstream.subset: subset_data,
        ICONS_QML: icons_qml(names, family),
        ICON_NOTICE: icon_notice(upstream, font_data, license_data),
    }


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[1])
    parser.add_argument(
        "--check", action="store_true", help="fail if a committed output is stale"
    )
    parser.add_argument(
        "--root", type=Path, default=REPO, help="the repository root (tests)"
    )
    parser.add_argument(
        "--cache",
        help="upstream download cache (default $MOV_FONT_CACHE or ~/.cache/...)",
    )
    args = parser.parse_args()
    try:
        files = outputs(args.root, cache_dir(args.cache))
    except Failure as failure:
        print(f"subset_icons: {failure}", file=sys.stderr)
        return 2
    stale = []
    for relative, data in files.items():
        path = args.root / relative
        if path.is_file() and path.read_bytes() == data:
            continue
        if args.check:
            stale.append(relative)
            continue
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)
        print(f"wrote {relative} ({len(data)} bytes)")
    if stale:
        print("stale (run tools/subset_icons.py):", *stale, sep="\n  ", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
