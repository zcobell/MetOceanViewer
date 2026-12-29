#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell
"""
Subset the Material Symbols Rounded icon font to the icons the QML uses.

    tools/dev/run.sh python3 tools/subset_icons.py                    # write the outputs
    tools/dev/run.sh python3 tools/subset_icons.py --check            # verify they are current
    tools/dev/run.sh python3 tools/subset_icons.py --verify-upstream  # Inter's release (package.yml, manual runs)

Inputs (docs/gui-design.md §6.3, §7):

    src/ui/qml/design/icons.txt          the icon names, one per line
    src/ui/qml/design/fonts/SOURCES.txt  the upstream pins: commit, paths, SHA-256

Outputs (committed; rerun after editing an input):

    src/ui/qml/design/fonts/MaterialSymbolsRounded.ttf  the subset, with the
        FILL, GRAD, opsz and wght axes and the filled glyphs FILL 1 selects;
        each filled glyph also has a codepoint of its own, FILLED_OFFSET past
        its icon's, so a filled icon does not depend on the text shaper
        applying GSUB FeatureVariations (Qt applies the axis to the outlines
        but not the substitution)
    src/ui/qml/design/Icons.qml          the Icons singleton: name -> codepoint,
        and `filledGlyphs`: codepoint -> its filled glyph's codepoint
    packaging/licenses/fonts/MaterialSymbols-Apache-2.0.txt
        the notice: what was changed and from which commit (Apache-2.0 §4(b)),
        then upstream's LICENSE

Both modes also verify the vendored Inter files and the Inter license text
against [inter] in SOURCES.txt, and that the fonts directory holds no font
SOURCES.txt does not list. --verify-upstream instead downloads Inter's
release archive and checks it, and the files it holds, against the same pins.

Upstream files are downloaded once per pin (the icon font is about 15 MB,
Inter's archive about 34 MB), verified by SHA-256, and kept in a cache:
$MOV_FONT_CACHE, else $XDG_CACHE_HOME/metoceanviewer/upstream-fonts, else
~/.cache/metoceanviewer/upstream-fonts. In the dev image ~ is the container's
HOME, ~/.cache/metoceanviewer-dev/home on the host. A cached file that does
not match its pin is downloaded again. The first download for a commit also
looks for an upstream NOTICE file (Apache-2.0 §4(d)) and fails if there is one.

The subset is byte-reproducible for one fontTools version, FONTTOOLS below; it
is pinned equal in tools/dev/requirements.txt and in the icon-font hooks'
additional_dependencies in .pre-commit-config.yaml (tools/test_subset_icons.py
checks), and the script refuses any other version.

Exit status: 0 current (or written), 1 stale (--check), 2 anything else: bad
input, a checksum mismatch, a failed download, a file it cannot read or write,
or the wrong fontTools.
"""

from __future__ import annotations  # TTFont in annotations, without fontTools

import argparse
import configparser
import hashlib
import http.client
import io
import json
import os
import re
import sys
import tempfile
import time
import urllib.error
import urllib.parse
import urllib.request
import zipfile
from dataclasses import dataclass
from pathlib import Path
from typing import override

# fontTools is needed to subset, not for --verify-upstream; a missing or
# different version is reported by require_fonttools().
try:
    import fontTools
    from fontTools import subset
    from fontTools.ttLib import TTFont
except ImportError:
    fontTools = None

# The fontTools version the committed subset was made with.
FONTTOOLS = "4.69.1"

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
# A filled glyph's codepoint: its icon's plus this, in Supplementary Private
# Use Area-A (U+F0000 to U+FFFFD), which no icon of the font uses.
FILLED_OFFSET = 0xF0000
# The FeatureVariations condition that selects the filled glyphs: FILL at
# its top (upstream's range starts at 0.99).
FILLED_MIN = 0.98
# The largest upstream file, Inter's release archive, is about 34 MB; anything
# far larger is not what was pinned.
MAX_DOWNLOAD = 64 * 1024 * 1024
# One download's whole time, and the most one socket operation may wait.
TOTAL_SECONDS = 300
SOCKET_TIMEOUT_SECONDS = 60
CHUNK = 1024 * 1024
RAW_HOST = "https://raw.githubusercontent.com/google/material-design-icons"
# Where an Apache-2.0 NOTICE file could be, besides the font's directory.
NOTICE_NAMES = ("NOTICE", "NOTICE.txt", "NOTICE.md")
SUBSET_NAME = re.compile(r"[A-Za-z0-9][A-Za-z0-9._-]*\.ttf")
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
    """Anything but a stale output: exit status 2."""


class NotFound(Exception):
    """The server answered 404."""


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


def require_fonttools() -> None:
    found = getattr(fontTools, "version", None)
    if found != FONTTOOLS:
        message = (
            f"needs fontTools {FONTTOOLS}, found {found or 'none'}: the subset's bytes "
            "depend on its version. Run it in the dev image "
            "(tools/dev/run.sh python3 tools/subset_icons.py) or through pre-commit"
        )
        raise Failure(message)


def read_file(path: Path) -> bytes:
    try:
        return path.read_bytes()
    except OSError as error:
        message = f"cannot read {path}: {error}"
        raise Failure(message) from error


def write_atomically(path: Path, data: bytes) -> None:
    """Write data to path through a temporary file, so no reader sees half of it."""
    try:
        path.parent.mkdir(parents=True, exist_ok=True)
        descriptor, temporary = tempfile.mkstemp(
            dir=path.parent, prefix=f".{path.name}."
        )
        try:
            with os.fdopen(descriptor, "wb") as file:
                file.write(data)
            # mkstemp makes the file 0600; a shared cache and the repository
            # want it readable by all.
            Path(temporary).chmod(0o644)
            Path(temporary).replace(path)
        except BaseException:
            Path(temporary).unlink(missing_ok=True)
            raise
    except OSError as error:
        message = f"cannot write {path}: {error}"
        raise Failure(message) from error


def read_sources(root: Path) -> configparser.ConfigParser:
    parser = configparser.ConfigParser(interpolation=None)
    parser.optionxform = str  # file names keep their case
    try:
        parser.read_string(
            read_file(root / SOURCES).decode("utf-8"), source=str(SOURCES)
        )
    except (UnicodeDecodeError, configparser.Error) as error:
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
    problems = []
    if not re.fullmatch(r"[0-9a-f]{40}", upstream.commit):
        problems.append(
            f"commit must be a full 40-digit SHA-1, not {upstream.commit!r}"
        )
    if not SUBSET_NAME.fullmatch(upstream.subset):
        problems.append(
            f"subset must be a plain .ttf file name, not {upstream.subset!r}"
        )
    problems.extend(
        f"{path!r} must be a relative path within the repository"
        for path in (upstream.font, upstream.codepoints, upstream.license_file)
        if path.startswith("/") or ".." in Path(path).parts
    )
    if problems:
        raise Failure("\n".join(f"{SOURCES}: {problem}" for problem in problems))
    return upstream


def pinned_inter_files(sources: configparser.ConfigParser) -> dict[str, str]:
    return {
        name: digest
        for name, digest in sources["inter"].items()
        if name.endswith(".ttf")
    }


def verify_inter(root: Path, sources: configparser.ConfigParser) -> None:
    """Check the Inter files and license text against their pins, and that no font is unlisted."""
    inter = sources["inter"]
    pinned = pinned_inter_files(sources)
    problems = []
    for name, digest in pinned.items():
        path = root / FONTS / name
        if not path.is_file():
            problems.append(f"{FONTS / name}: missing")
        elif sha256(read_file(path)) != digest:
            problems.append(f"{FONTS / name}: SHA-256 differs from {SOURCES}")
    listed = pinned.keys() | {upstream_pins(sources).subset}  # the subset: an output
    try:
        present = sorted((root / FONTS).iterdir())
    except OSError as error:
        message = f"cannot list {root / FONTS}: {error}"
        raise Failure(message) from error
    problems.extend(
        f"{FONTS / path.name}: a font {SOURCES} does not list"
        for path in present
        if path.suffix.lower() in {".ttf", ".otf", ".woff", ".woff2"}
        and path.name not in listed
    )
    notice = root / INTER_NOTICE
    if not notice.is_file() or sha256(read_file(notice)) != inter.get("license_sha256"):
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


class _HttpsOnly(urllib.request.HTTPRedirectHandler):
    """Follow redirects to https only: a pinned download never drops to http."""

    @override
    def redirect_request(
        self,
        req: urllib.request.Request,
        fp: object,
        code: int,
        msg: str,
        headers: object,
        newurl: str,
    ) -> urllib.request.Request | None:
        if urllib.parse.urlsplit(newurl).scheme != "https":
            message = f"{req.full_url}: refused a redirect to {newurl}"
            raise Failure(message)
        return super().redirect_request(req, fp, code, msg, headers, newurl)


_OPENER = urllib.request.build_opener(_HttpsOnly)


def download(url: str) -> bytes:
    """Return the body at url. Raises NotFound on a 404, Failure on any other error."""
    request = urllib.request.Request(
        url, headers={"User-Agent": "metoceanviewer-tools"}
    )
    deadline = time.monotonic() + TOTAL_SECONDS
    chunks = []
    size = 0
    try:
        with _OPENER.open(request, timeout=SOCKET_TIMEOUT_SECONDS) as response:
            while chunk := response.read(CHUNK):
                size += len(chunk)
                if size > MAX_DOWNLOAD:
                    message = f"{url}: larger than {MAX_DOWNLOAD} bytes"
                    raise Failure(message)
                if time.monotonic() > deadline:
                    message = f"{url}: not downloaded within {TOTAL_SECONDS} s"
                    raise Failure(message)
                chunks.append(chunk)
    except urllib.error.HTTPError as error:
        if error.code == 404:
            raise NotFound(url) from error
        message = f"cannot download {url}: {error}"
        raise Failure(message) from error
    except (OSError, http.client.HTTPException, ValueError) as error:
        message = f"cannot download {url}: {error}"
        raise Failure(message) from error
    return b"".join(chunks)


def fetch_cached(cached: Path, url: str, digest: str) -> bytes:
    """Return the file at url: the cached copy if it matches digest, else downloaded and cached."""
    if cached.is_file():
        data = read_file(cached)
        if sha256(data) == digest:
            return data
        print(
            f"{cached}: {len(data)} bytes, SHA-256 {sha256(data)}, not the pinned "
            f"{digest}; downloading it again",
            file=sys.stderr,
        )
    print(f"downloading {url}", file=sys.stderr)
    try:
        data = download(url)
    except NotFound as error:
        message = f"cannot download {url}: not found"
        raise Failure(message) from error
    if sha256(data) != digest:
        message = f"{url}: {len(data)} bytes, SHA-256 {sha256(data)}, but {SOURCES} pins {digest}"
        raise Failure(message)
    write_atomically(cached, data)
    return data


def fetch(cache: Path, upstream: Upstream, path: str, digest: str) -> bytes:
    """Return the upstream file at the pinned commit, verified."""
    return fetch_cached(
        cache / upstream.commit / Path(path).name,
        raw_url(upstream.commit, path),
        digest,
    )


def check_no_notice(cache: Path, upstream: Upstream) -> None:
    """
    Check that upstream has no NOTICE file (Apache-2.0 §4(d): one would have to ship).

    Checked once per pinned commit; the cache remembers the answer. A 404 is
    trusted only after the LICENSE of the same commit was found in this run.
    """
    checked = cache / upstream.commit / "no-notice"
    if checked.is_file():
        return
    license_url = raw_url(upstream.commit, upstream.license_file)
    try:
        download(license_url)
    except NotFound as error:
        message = f"{license_url}: not found, so a missing NOTICE cannot be told from a wrong URL"
        raise Failure(message) from error
    directories = ("", f"{Path(upstream.font).parent.as_posix()}/")
    found = []
    for path in (
        directory + name for directory in directories for name in NOTICE_NAMES
    ):
        try:
            download(raw_url(upstream.commit, path))
        except NotFound:
            continue
        found.append(path)
    if found:
        message = f"upstream has a NOTICE file ({', '.join(found)}): ship it beside the license (Apache-2.0 §4(d)) and update this script"
        raise Failure(message)
    write_atomically(checked, b"")


def verify_upstream_inter(root: Path, cache: Path) -> None:
    """Check Inter's release archive, and the files taken from it, against SOURCES.txt."""
    inter = read_sources(root)["inter"]
    try:
        url, digest, version = inter["url"], inter["sha256"], inter["version"]
        archive_dir, license_member = inter["archive_dir"], inter["license_member"]
        license_digest = inter["license_sha256"]
    except KeyError as error:
        message = f"{SOURCES}: [inter] lacks {error}"
        raise Failure(message) from error
    name = Path(urllib.parse.urlsplit(url).path).name
    data = fetch_cached(cache / f"inter-{version}" / name, url, digest)
    members = {
        f"{archive_dir}/{file}": pin
        for file, pin in pinned_inter_files(read_sources(root)).items()
    }
    members[license_member] = license_digest
    problems = []
    try:
        with zipfile.ZipFile(io.BytesIO(data)) as archive:
            for member, pin in members.items():
                try:
                    content = archive.read(member)
                except KeyError:
                    problems.append(f"{name}: no {member}")
                    continue
                if sha256(content) != pin:
                    problems.append(f"{name}: {member} is not the one {SOURCES} pins")
    except zipfile.BadZipFile as error:
        message = f"{name}: {error}"
        raise Failure(message) from error
    if problems:
        raise Failure("\n".join(problems))
    print(f"{name}: {len(members)} files match {SOURCES}")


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
        lines = read_file(root / NAMES).decode("utf-8").splitlines()
    except UnicodeDecodeError as error:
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


def filled_substitutions(font: TTFont) -> dict[str, str]:
    """
    Return glyph -> filled glyph, from the FILL feature variations.

    They are the single substitutions of the FeatureVariations records whose
    only condition is FILL at its top.
    """
    gsub = font["GSUB"].table
    axes = [axis.axisTag for axis in font["fvar"].axes]
    variations = getattr(gsub, "FeatureVariations", None)
    if variations is None:
        message = "the subset has no GSUB FeatureVariations for FILL"
        raise Failure(message)
    lookups: list[int] = []
    for record in variations.FeatureVariationRecord:
        conditions = record.ConditionSet.ConditionTable
        if (
            len(conditions) == 1
            and axes[conditions[0].AxisIndex] == "FILL"
            and (conditions[0].FilterRangeMinValue >= FILLED_MIN)
        ):
            for substitution in record.FeatureTableSubstitution.SubstitutionRecord:
                lookups.extend(substitution.Feature.LookupListIndex)
    mapping: dict[str, str] = {}
    for index in lookups:
        lookup = gsub.LookupList.Lookup[index]
        for table in lookup.SubTable:
            single = table.ExtSubTable if lookup.LookupType == 7 else table
            if not hasattr(single, "mapping"):
                message = f"GSUB lookup {index} for FILL is not a single substitution"
                raise Failure(message)
            mapping.update(single.mapping)
    return mapping


def add_filled_codepoints(font: TTFont, names: dict[str, int]) -> dict[int, int]:
    """
    Give each icon's filled glyph a codepoint of its own.

    It is FILLED_OFFSET past the icon's, in a format 12 cmap beside the BMP
    one. Returns icon -> filled codepoint, for the icons that have a filled
    glyph.
    """
    from fontTools.ttLib.tables._c_m_a_p import CmapSubtable  # noqa: PLC0415

    cmap = font.getBestCmap()
    to_filled = filled_substitutions(font)
    filled = {
        cp: cp + FILLED_OFFSET for cp in sorted(names.values()) if cmap[cp] in to_filled
    }
    full = dict(cmap)
    full.update({filled[cp]: to_filled[cmap[cp]] for cp in filled})
    table = CmapSubtable.newSubtable(12)
    table.platformID, table.platEncID, table.language = 3, 10, 0
    table.cmap = full
    font["cmap"].tables = [t for t in font["cmap"].tables if t.format != 12] + [table]
    return filled


def make_subset(
    font_data: bytes, names: dict[str, int], upstream: Upstream
) -> tuple[bytes, str, dict[int, int]]:
    """
    Return the subset font's bytes and family name, and the filled codepoints.

    The filled codepoints are add_filled_codepoints' map.
    """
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
    filled = add_filled_codepoints(font, names)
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
    return out.getvalue(), family_name(font), filled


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


def icons_qml(names: dict[str, int], family: str, filled: dict[int, int]) -> bytes:
    # No comment line may start with "qmllint": qmllint reads it as a directive.
    properties = "\n".join(
        f"    readonly property string {name}: {qml_string(cp)}"
        for name, cp in names.items()
    )
    filled_rows = ",\n".join(
        f"            {qml_string(cp)}: {qml_string(filled[cp])}"
        for cp in sorted(filled)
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
    readonly property string fontFamily: {json.dumps(family)}
    // Each icon's filled glyph (FILL 1), at a codepoint of its own: Icon
    // shows it when filled, so no shaping step is needed to fill an icon.
    readonly property var filledGlyphs: ({{
{filled_rows}
        }})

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
wght axes, gives each filled glyph a codepoint of its own, and adds a
description to its name table.

{copyright_line}
Licensed under the Apache License, Version 2.0, reproduced below from the
LICENSE file of that commit. The repository has no NOTICE file.

------------------------------------------------------------------------------

""".encode()
        + license_text
    )


def outputs(root: Path, cache: Path) -> dict[Path, bytes]:
    require_fonttools()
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
    try:
        codepoints = parse_codepoints(codepoints_data.decode("utf-8"))
    except UnicodeDecodeError as error:
        message = f"{upstream.codepoints}: {error}"
        raise Failure(message) from error
    names = read_names(root, codepoints)
    subset_data, family, filled = make_subset(font_data, names, upstream)
    return {
        FONTS / upstream.subset: subset_data,
        ICONS_QML: icons_qml(names, family, filled),
        ICON_NOTICE: icon_notice(upstream, font_data, license_data),
    }


def update(root: Path, files: dict[Path, bytes], *, check: bool) -> list[Path]:
    """Write the outputs that differ (atomically), or with check only list them."""
    stale = []
    for relative, data in files.items():
        path = root / relative
        if path.is_file() and read_file(path) == data:
            continue
        stale.append(relative)
        if not check:
            write_atomically(path, data)
            print(f"wrote {relative} ({len(data)} bytes)")
    return stale


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[1])
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument(
        "--check", action="store_true", help="fail if a committed output is stale"
    )
    mode.add_argument(
        "--verify-upstream",
        action="store_true",
        help="download Inter's release and check it against SOURCES.txt",
    )
    parser.add_argument(
        "--root", type=Path, default=REPO, help="the repository root (tests)"
    )
    parser.add_argument(
        "--cache",
        help="upstream download cache (default $MOV_FONT_CACHE, else $XDG_CACHE_HOME or ~/.cache, /metoceanviewer/upstream-fonts)",
    )
    args = parser.parse_args()
    cache = cache_dir(args.cache)
    try:
        if args.verify_upstream:
            verify_upstream_inter(args.root, cache)
            return 0
        stale = update(args.root, outputs(args.root, cache), check=args.check)
    except (Failure, OSError) as failure:
        print(f"subset_icons: {failure}", file=sys.stderr)
        return 2
    if args.check and stale:
        print("stale (run tools/subset_icons.py):", *stale, sep="\n  ", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
