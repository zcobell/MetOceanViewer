#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell
r"""
Write the made-up v4 sessions of tests/fixtures/io/session/.

v4 left two sessions behind (legacy_*.mvs), both of its version 2. These stand
for the versions and the accidents that no real file is at hand for; each is
written as v4's writer of that version did (docs/legacy-formats.md 10), says so
in its global attribute `comment`, which no file of v4 has, and names data files
that do not exist.

    docker run --rm --network none --user "$(id -u):$(id -g)" \
      --volume "$PWD:$PWD" --workdir "$PWD" \
      metoceanviewer-compliance:<tag> python3 tools/make_legacy_sessions.py

in the image tools/check_station_netcdf.sh builds, which has netCDF4 pinned.
The outputs are committed; tests/io/test_legacy_session.cpp says what each must
read as.
"""

from pathlib import Path

import netCDF4

OUT = Path(__file__).resolve().parent.parent / "tests/fixtures/io/session"
COMMENT = "Made up by tools/make_legacy_sessions.py for the tests; not written by MetOceanViewer 4"

ROW_COLUMNS = {
    "filename": str,
    "colors": str,
    "names": str,
    "filetype": "i4",
    "coldstartdate": str,
    "stationfile": str,
    "xshift": "f8",
    "yshift": "f8",
    "units": "f8",
    "checkState": "i4",
    "epsg": "i4",
    "dflowvar": str,
    "layer": "i4",
    "linestyle": "i4",
}
CHART = {
    "plottitle": (str, "Hurricane"),
    "xlabel": (str, "Date"),
    "ylabel": (str, "Water level (ft)"),
    "precision": ("i4", 3),
    "startdate": (str, "2012-08-26 00:00:00"),
    "enddate": (str, "2012-08-31 00:00:00"),
    "ymin": ("f8", 0.0),
    "ymax": ("f8", 0.0),
    "autodate": ("i4", 1),
    "autoy": ("i4", 1),
}
DEFAULTS = {
    "colors": "#0000ff",
    "coldstartdate": "2018-10-26 09:30:00",
    "stationfile": "",
    "xshift": 0.0,
    "yshift": 0.0,
    "units": 1.0,
    "checkState": 1,
    "epsg": 4326,
    "dflowvar": "",
    "layer": 1,
    "linestyle": 1,
}


def write(
    name: str,
    rows: list[dict[str, object]],
    chart: dict[str, object] | None = None,
    without: tuple[str, ...] = (),
    written: int | None = None,
) -> None:
    """Write a session of `rows` (over DEFAULTS), of which the first `written` reach the file."""
    with netCDF4.Dataset(OUT / name, "w", format="NETCDF4") as nc:
        nc.comment = COMMENT
        nc.createDimension("ntimeseries", len(rows))
        nc.createDimension("one", 1)
        columns = {
            column: nc.createVariable(f"timeseries_{column}", kind, ("ntimeseries",))
            for column, kind in ROW_COLUMNS.items()
            if column not in without
        }
        for column, (kind, value) in CHART.items():
            nc.createVariable(f"timeseries_{column}", kind, ("one",))[0] = (
                chart or {}
            ).get(column, value)
        for i, row in enumerate(rows[:written]):
            for column, variable in columns.items():
                variable[i] = {**DEFAULTS, **row}[column]


def main() -> None:
    """Write every made-up session."""
    # Version 4.5 on Windows: every kind, drives and a server, a D-Flow row,
    # the chart's own days and range.
    write(
        "made_up_v4_5.mvs",
        [
            {
                "filename": "../run/fort.61.nc",
                "names": "Run",
                "filetype": 0,
                "coldstartdate": "2012-08-20 00:00:00",
                "xshift": -5.0,
                "units": 3.28084,
                "yshift": 0.5,
            },
            {
                "filename": "../dflow/his.nc",
                "names": "D-Flow",
                "filetype": 1,
                "epsg": 26915,
                "dflowvar": "waterlevel",
                "layer": 3,
                "linestyle": 2,
            },
            {
                "filename": "D:/observed/stations.nc",
                "names": "Observed",
                "filetype": 2,
                "linestyle": 0,
            },
            {
                "filename": "../run/fort.61",
                "names": "Text run",
                "filetype": 3,
                "coldstartdate": "2012-08-20 00:00:00",
                "stationfile": "../run/stations.csv",
                "units": 1.05,
            },
            {
                "filename": "//server/share/marks.imeds",
                "names": "Küste",
                "filetype": 4,
                "checkState": 0,
            },
        ],
        chart={"autodate": 0, "autoy": 0, "ymin": -2.0, "ymax": 6.5},
    )
    # Version 3.0.2, whose 3 was IMEDS, with a last day that ends at 23:59:59.
    write(
        "made_up_v3_0_2.mvs",
        [{"filename": "gauge.imeds", "names": "Gauge", "filetype": 3}],
        chart={"autodate": 0, "enddate": "2012-08-31 23:59:59"},
        without=("linestyle",),
    )
    # A save that failed after the first of two rows.
    write(
        "made_up_cut_off.mvs",
        [
            {"filename": "a.imeds", "names": "A", "filetype": 4},
            {"filename": "b.imeds", "names": "B", "filetype": 4},
        ],
        written=1,
    )


if __name__ == "__main__":
    main()
