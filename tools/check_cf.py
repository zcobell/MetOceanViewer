#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell
"""
Format compliance of the v5 station netCDF files (docs/station-netcdf.md 14.2).

For each canonical file in DIR (station_timeseries_*.nc, written by the
station_nc_fixtures test executable):

  1. IOOS compliance-checker, test cf:1.11: fails on any failed required check
     (an "error") and on any failed recommended check (a "warning") that
     tools/cf_waivers.txt does not waive.
  2. cfchecks (the CF checker) on a copy whose Conventions is rewritten to
     CF-1.8, the newest version cfchecker 4.1.0 supports: fails on any ERROR,
     and on any WARN that tools/cf_waivers.txt does not waive (as
     "<file stem>: cfchecks WARN: ...").
  3. xarray smoke test: open_dataset with CF decoding; for the two SN 9 files
     and the three daily files the decoded values, times, strings and fills
     are compared with what the C++ tables and daily values hold, and for a
     daily file its basis, cell methods and decoded bounds.
  4. `ncdump -h` equals the committed CDL in CDL_DIR (application version
     masked); so does that of ncdump_probe.nc, which pins the header dumper the
     C++ golden tests use to the real ncdump.

Exit status 0 when every file passes every check, 1 otherwise. Needs the
pinned packages of tools/compliance/requirements.txt, udunits2 and ncdump:
run it through tools/check_station_netcdf.sh or the format-compliance CI job.
"""

from __future__ import annotations

import argparse
import contextlib
import difflib
import io
import math
import os
import re
import shutil
import subprocess
import sys
import tempfile
from collections.abc import Iterable, Iterator
from dataclasses import dataclass, field
from pathlib import Path

import netCDF4
import numpy as np
import xarray as xr
from compliance_checker.runner import CheckSuite

# IOOS compliance-checker weights: 3 = required (error), 2 = recommended
# (warning), 1 = suggestion (not checked).
HIGH, MEDIUM = 3, 2
APP_VERSION = re.compile(
    r"MetOceanViewer [0-9]+\.[0-9]+\.[0-9]+(-(dev(\+[0-9a-f]+)?|[a-z]+\.[0-9]+))?"
)


@dataclass
class Report:
    """What one file's checks found."""

    name: str
    failures: list[str] = field(default_factory=list)
    notes: list[str] = field(default_factory=list)

    def fail(self, message: str) -> None:
        self.failures.append(message)

    def note(self, message: str) -> None:
        self.notes.append(message)


def load_waivers(path: Path) -> list[re.Pattern[str]]:
    """
    Read the waivers: one regular expression per non-comment line.

    Each is matched from the start of "<file stem>: <finding>", where the
    finding is the IOOS text "<check name>: <message>" or "cfchecks <WARN
    line>": a waiver names the files and the check it waives.
    """
    patterns = []
    for raw in path.read_text(encoding="utf-8").splitlines():
        line = raw.strip()
        if line and not line.startswith("#"):
            patterns.append(re.compile(line))
    return patterns


def ioos_findings(path: Path) -> list[tuple[int, str]]:
    """(weight, "<check>: <message>") for each failed cf:1.11 check."""
    suite = CheckSuite()
    suite.load_all_available_checkers()
    dataset = suite.load_dataset(str(path))
    with contextlib.redirect_stdout(io.StringIO()):
        groups = suite.run_all(dataset, ["cf:1.11"], skip_checks=[])
    results, errors = groups["cf:1.11"]
    findings = [(HIGH, f"checker exception: {name}: {e}") for name, e in errors.items()]
    for result in flatten(results):
        scored, possible = (
            result.value if isinstance(result.value, tuple) else (result.value, True)
        )
        if scored == possible:
            continue
        for message in result.msgs or ["(no message)"]:
            findings.append((result.weight, f"{result.name}: {message}"))
    return findings


def flatten(results: Iterable) -> Iterator:
    """Every result and, depth first, its children."""
    for result in results:
        yield result
        yield from flatten(getattr(result, "children", None) or [])


def check_ioos(
    path: Path, waivers: list[re.Pattern[str]], used: set[str], report: Report
) -> None:
    """
    Fail on IOOS errors, and on warnings no waiver matches.

    A waiver matches from the start of "<file stem>: <finding>" (it names
    the files and the section, so it cannot match elsewhere). The waivers that
    matched are added to `used`.
    """
    for weight, text in ioos_findings(path):
        if weight >= HIGH:
            report.fail(f"IOOS error: {text}")
        elif weight == MEDIUM:
            matched = [w.pattern for w in waivers if w.match(f"{path.stem}: {text}")]
            if matched:
                used.update(matched)
                report.note(f"IOOS warning (waived): {text}")
            else:
                report.fail(f"IOOS warning: {text}")


def check_cfchecks(
    path: Path,
    tables: Path,
    waivers: list[re.Pattern[str]],
    used: set[str],
    report: Report,
) -> None:
    with tempfile.TemporaryDirectory() as scratch:
        copy = Path(scratch) / path.name
        shutil.copyfile(path, copy)
        with netCDF4.Dataset(copy, "a") as ds:
            ds.Conventions = "CF-1.8"
        run = subprocess.run(
            [
                "cfchecks",
                "-v",
                "1.8",
                "-s",
                str(tables / "cf-standard-name-table.xml"),
                "-a",
                str(tables / "area-type-table.xml"),
                "-r",
                str(tables / "standardized-region-list.xml"),
                str(copy),
            ],
            capture_output=True,
            text=True,
            check=False,
        )
    output = run.stdout + run.stderr
    bad = [
        line.strip()
        for line in output.splitlines()
        if re.match(r"\s*(ERROR|WARN):", line)
    ]
    # A WARN (never an ERROR) a waiver matches as "<stem>: cfchecks <line>" is
    # allowed.
    waived = 0
    for line in bad:
        finding = f"{path.stem}: cfchecks {line}"
        matched = [w.pattern for w in waivers if w.match(finding)]
        if matched and line.startswith("WARN:"):
            used.update(matched)
            waived += 1
            report.note(f"cfchecks warning (waived): {line}")
        else:
            report.fail(f"cfchecks: {line}")
    errors = re.search(r"ERRORS detected:\s*(\d+)", output)
    warnings = re.search(r"WARNINGS given:\s*(\d+)", output)
    if not errors or not warnings:
        report.fail(f"cfchecks: no summary (exit {run.returncode}): {output[-400:]}")
        return
    if int(errors.group(1)) or int(warnings.group(1)) != waived:
        report.fail(f"cfchecks: {errors.group(0)}, {warnings.group(0)}")
    # cfchecks 4.1.0 exits with sys.exit(errors) on errors, else
    # sys.exit(-warnings): the only nonzero status allowed is the one of
    # exactly the waived warnings and no error.
    if run.returncode != (-waived) % 256:
        report.fail(f"cfchecks: exit status {run.returncode}")
    infos = [
        line.strip() for line in output.splitlines() if re.match(r"\s*INFO:", line)
    ]
    report.note(f"cfchecks: 0 errors, {waived} waived warnings, {len(infos)} INFO")
    for line in infos:
        report.note(f"cfchecks   {line}")


# What the C++ tables and daily values of station_nc_canonical.cpp hold (SN 9,
# SN 16 for the daily files). Times are milliseconds since 1970-01-01; a daily
# file's are each day's 00:00.
T0 = 1700000000000
DAY = 86400000
D0 = 19723 * DAY  # 2024-01-01
POTOMAC = "POTOMAC RIVER NEAR WASH, DC LITTLE FALLS PUMP STA"
EXPECTED = {
    "station_timeseries_orthogonal": {
        "ids": ["8761724", "8760922"],
        "names": ["Grand Isle, LA", "Pilots Station East, SW Pass"],
        "times": [[T0 + k * 360000 for k in range(4)]] * 2,
        "variables": {
            "water_level": [[0.5, 0.6, 0.7, 0.8], [1.0, None, 1.2, 1.3]],
            "water_temperature": [[20.0, 21.0, 22.0, 23.5], [None] * 4],
        },
    },
    "station_timeseries_incomplete": {
        "ids": ["8761724", "8760922"],
        "names": ["Grand Isle, LA", "Pilots Station East, SW Pass"],
        "times": [
            [T0, T0 + 360000, T0 + 720000],
            [T0 + k * 900000 for k in range(5)],
        ],
        "variables": {
            "water_level": [[0.5, 0.6, 0.7], [1.0, None, 1.2, 1.3, 1.4]],
            "water_temperature": [[20.0, 21.0, 22.0], [None] * 5],
        },
    },
    "station_timeseries_daily_orthogonal": {
        "ids": ["USGS-01646500", "USGS-01638500"],
        "names": [POTOMAC, "POTOMAC RIVER AT POINT OF ROCKS, MD"],
        "times": [[D0, D0 + DAY, D0 + 2 * DAY]] * 2,
        "variables": {"discharge": [[350.5, 342.25, None], [301.0, 298.75, 290.5]]},
        "cell_methods": "time: mean",
    },
    "station_timeseries_daily_incomplete": {
        "ids": ["USGS-01646500", "USGS-02431011"],
        "names": [POTOMAC, "TENN-TOM WATERWAY AT LOCK A NEAR AMORY, MS"],
        "times": [[D0, D0 + DAY, D0 + 2 * DAY], [D0 + DAY, D0 + 4 * DAY]],
        "variables": {"water_level": [[1.25, 1.5, 1.75], [2.5, None]]},
        "cell_methods": "time: maximum",
        "sublocations": ["", "Tailwater"],
    },
    "station_timeseries_daily_spread": {
        "ids": ["USGS-01646500"],
        "names": [POTOMAC],
        "times": [[D0, D0 + DAY]],
        "variables": {"water_temperature": [[0.5, 0.75]]},
        "cell_methods": "time: standard_deviation",
    },
}
EPOCH = np.datetime64("1970-01-01T00:00:00", "ms")


def same(values: list[float], expected: list[float | None]) -> bool:
    """Whether each value equals the expected one; None stands for NaN."""
    if len(values) != len(expected):
        return False
    return all(
        (e is None and math.isnan(v))
        or (e is not None and not math.isnan(v) and v == e)
        for v, e in zip(values, expected, strict=True)
    )


def as_ms(decoded: np.ndarray) -> list[int]:
    """Return decoded datetime64 values as milliseconds since 1970-01-01."""
    return [int((t - EPOCH) / np.timedelta64(1, "ms")) for t in decoded]


def station_row(var: xr.DataArray, s: int) -> np.ndarray:
    """Return the values of station `s`: all of a 1-D variable, else row s."""
    return var.values if var.dims[0] != "station" else var.values[s]


def check_times(ds: xr.Dataset, expected: dict, report: Report) -> None:
    """Check the decoded times of each station, and NaT padding."""
    for s, times in enumerate(expected["times"]):
        decoded = station_row(ds["time"], s)
        if as_ms(decoded[: len(times)]) != times:
            report.fail(f"xarray: station {s} times {as_ms(decoded)} != {times}")
        if not np.all(np.isnat(decoded[len(times) :])):
            report.fail(f"xarray: station {s} time padding is not NaT")


def check_days(ds: xr.Dataset, expected: dict, report: Report) -> None:
    """
    Check a daily file (SN 16).

    The basis and the cell method say what the values are, and the decoded
    bounds are each day's [00:00, next 00:00).
    """
    if ds["time"].attrs.get("time_basis") != "local_calendar_day":
        report.fail("xarray: time has no time_basis local_calendar_day")
    for var in expected["variables"]:
        methods = ds[var].attrs.get("cell_methods")
        if methods != expected["cell_methods"]:
            report.fail(f"xarray: {var} cell_methods {methods!r}")
    bounds = ds[ds["time"].encoding.get("bounds", "time_bnds")]
    for s, times in enumerate(expected["times"]):
        cells = station_row(bounds, s)
        starts = as_ms(cells[: len(times), 0])
        ends = as_ms(cells[: len(times), 1])
        if starts != times or ends != [t + DAY for t in times]:
            report.fail(f"xarray: station {s} bounds {starts}, {ends}")
        if not np.all(np.isnat(cells[len(times) :])):
            report.fail(f"xarray: station {s} bounds padding is not NaT")
    if "sublocations" in expected:
        found = [str(s) for s in ds["sublocation"].values]
        if found != expected["sublocations"]:
            report.fail(f"xarray: sublocation {found!r}")


def check_xarray(path: Path, report: Report) -> None:
    with xr.open_dataset(path, decode_cf=True) as ds:
        ds.load()
        expected = EXPECTED.get(path.stem)
        if expected is None:
            report.note(f"xarray: decoded {len(ds.data_vars)} variables")
            return
        if [str(s) for s in ds["station_id"].values] != expected["ids"]:
            report.fail(f"xarray: station_id {ds['station_id'].values!r}")
        if [str(s) for s in ds["station_name"].values] != expected["names"]:
            report.fail(f"xarray: station_name {ds['station_name'].values!r}")
        check_times(ds, expected, report)
        for var, rows in expected["variables"].items():
            for s, values in enumerate(rows):
                row = [float(x) for x in ds[var].values[s]]
                if not same(row[: len(values)], values):
                    report.fail(f"xarray: {var}[{s}] = {row}, expected {values}")
                if any(not np.isnan(x) for x in row[len(values) :]):
                    report.fail(f"xarray: {var}[{s}] padding is not NaN")
        if ds["time"].ndim == 1 and "time" not in ds.indexes:
            report.fail("xarray: the orthogonal time is not an index")
        if "cell_methods" in expected:
            check_days(ds, expected, report)
            report.note("xarray: days, bounds and cell methods as written")
        report.note("xarray: values, times, strings and fills as written")


def check_cdl(path: Path, cdl_dir: Path, report: Report) -> None:
    golden_path = cdl_dir / f"{path.stem}.cdl"
    if not golden_path.exists():
        report.fail(f"ncdump: no golden {golden_path}")
        return
    run = subprocess.run(
        ["ncdump", "-h", str(path)], capture_output=True, text=True, check=False
    )
    if run.returncode != 0:
        report.fail(f"ncdump: exit {run.returncode}: {run.stderr.strip()}")
        return
    actual = APP_VERSION.sub("MetOceanViewer X.Y.Z", run.stdout)
    golden = APP_VERSION.sub(
        "MetOceanViewer X.Y.Z", golden_path.read_text(encoding="utf-8")
    )
    if actual != golden:
        diff = "".join(
            difflib.unified_diff(
                golden.splitlines(keepends=True),
                actual.splitlines(keepends=True),
                str(golden_path),
                "ncdump -h",
            )
        )
        report.fail(f"ncdump -h differs from the golden CDL:\n{diff}")
    else:
        report.note("ncdump -h equals the golden CDL")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument(
        "dir", type=Path, help="directory of the files station_nc_fixtures wrote"
    )
    parser.add_argument(
        "--cdl", type=Path, required=True, help="directory of the golden CDL"
    )
    parser.add_argument(
        "--tables",
        type=Path,
        default=Path(os.environ.get("CF_TABLES", ".")),
        help="directory of the pinned CF tables tools/compliance/setup.sh "
        "installs: the standard names, area types and region names "
        "(default: $CF_TABLES)",
    )
    parser.add_argument(
        "--waivers",
        type=Path,
        default=Path(__file__).with_name("cf_waivers.txt"),
        help="IOOS warnings that are allowed (default: tools/cf_waivers.txt)",
    )
    args = parser.parse_args()

    waivers = load_waivers(args.waivers)
    # Both checkers read the pinned tables, never the network.
    os.environ["CF_STANDARD_NAME_TABLE"] = str(
        args.tables / "cf-standard-name-table.xml"
    )
    used: set[str] = set()
    files = sorted(args.dir.glob("station_timeseries_*.nc"))
    if not files:
        print(f"check_cf: no station_timeseries_*.nc in {args.dir}", file=sys.stderr)
        return 1
    reports = []
    for path in files:
        report = Report(path.name)
        check_ioos(path, waivers, used, report)
        check_cfchecks(path, args.tables, waivers, used, report)
        check_xarray(path, report)
        check_cdl(path, args.cdl, report)
        reports.append(report)
    probe = args.dir / "ncdump_probe.nc"
    report = Report(probe.name)
    check_cdl(probe, args.cdl, report)
    reports.append(report)
    report = Report(args.waivers.name)
    for waiver in waivers:
        if waiver.pattern not in used:
            report.fail(f"waiver matched nothing (remove it): {waiver.pattern}")
    reports.append(report)

    for report in reports:
        status = "FAIL" if report.failures else "ok"
        print(f"[{status}] {report.name}")
        for line in report.notes:
            print(f"    {line}")
        for line in report.failures:
            print(f"    FAILED: {line}")
    failed = sum(1 for r in reports if r.failures)
    print(f"check_cf: {len(reports) - failed} of {len(reports)} checks pass")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
