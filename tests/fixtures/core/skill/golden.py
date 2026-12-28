# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell
"""
Expected measures of a model against observations, computed without C++.

Standard library only. The CSV text is read as fractions.Fraction, so the unit
conversion, the interpolation and every sum are exact; the one root is taken
with 50 digits, and the only rounding to a double is the printing. The C++ core
works in floating point (Welford moments, std::lerp), so agreement within 1e-12
is evidence for both.

    python3 golden.py                  print golden.txt
    python3 golden.py --check FILE     exit 1 if FILE differs from the output

The CTest test `skill_golden_is_current` runs --check on the committed file.

A case is `<case>.csv` with rows `observed|modeled,<ms>,<value>|missing|dry`.
Rules, from docs/phase6-design.md section 3.2, with o observed, m modeled,
e = m - o:
  - everything in the observed unit, converted before anything else;
  - m at an equal time is the sample itself; else it is interpolated between
    the samples before and after, both values at most 61 minutes apart;
  - bias = mean(e), rmse = sqrt(mean(e^2)), r2 = the squared correlation (none
    for 2 times), willmott = 1 - sum(e^2) / sum((|m - mean o| + |o - mean o|)^2),
    nash_sutcliffe = 1 - sum(e^2) / sum((o - mean o)^2),
    scatter_index = rmse / mean o for waves, periods and speeds.

Output lines are `<case> <key> <value>`; floats are repr() (shortest
round-trip), `none` is a measure that does not exist.
"""

import argparse
import csv
import math
import statistics
import sys
from decimal import Decimal, localcontext
from fractions import Fraction
from itertools import pairwise
from pathlib import Path
from typing import NamedTuple

LONGEST_STEP_MS = 61 * 60 * 1000


class Case(NamedTuple):
    """How the modeled values become the observed unit, and what is measured."""

    scale: Fraction = Fraction(1)
    offset: Fraction = Fraction(0)
    has_scatter_index: bool = False


CASES: dict[str, Case] = {
    "surge_m": Case(),
    "surge_ft": Case(scale=Fraction(10000, 3048)),  # a run in m, a gauge in ft
    "waves": Case(has_scatter_index=True),
    "temperature": Case(scale=Fraction(9, 5), offset=Fraction(32)),  # degC, degF
    "two_times": Case(),
    "three_times": Case(),
    "constant_observed": Case(),
    "constant_modeled": Case(),
    "both_constant": Case(),
    "step_limit": Case(),
}

Series = list[tuple[int, Fraction | None]]
Pairs = list[tuple[Fraction, Fraction]]


def read_case(path: Path) -> tuple[Series, Series]:
    """Return the observed and the modeled series; None is missing or dry."""
    series: dict[str, Series] = {"observed": [], "modeled": []}
    with path.open(newline="") as handle:
        for name, ms, text in csv.reader(handle):
            value = None if text in ("missing", "dry") else Fraction(text)
            series[name].append((int(ms), value))
    return series["observed"], series["modeled"]


def modeled_at(model: Series, t: int) -> Fraction | None:
    """Return the model at t: a scan of every sample and every neighboring pair."""
    for time, value in model:
        if time == t:
            return value
    for (t0, v0), (t1, v1) in pairwise(model):
        if t0 < t < t1:
            if v0 is None or v1 is None or t1 - t0 > LONGEST_STEP_MS:
                return None
            return v0 + (v1 - v0) * Fraction(t - t0, t1 - t0)
    return None


def matched(observed: Series, model: Series) -> Pairs:
    """Return (observed, modeled) at every matched time."""
    both = ((o, modeled_at(model, t)) for t, o in observed)
    return [(o, m) for o, m in both if o is not None and m is not None]


def root(value: Fraction) -> float:
    """Return the square root, computed with 50 digits."""
    with localcontext() as context:
        context.prec = 50
        return float((Decimal(value.numerator) / Decimal(value.denominator)).sqrt())


def fmt(value: Fraction | float | None) -> str:
    """Format a value as its nearest double, or `none`."""
    return "none" if value is None else repr(float(value))


def cross_check(pairs: Pairs, r2: Fraction | None) -> None:
    """Exit unless the standard library's correlation agrees with r2."""
    if r2 is None:
        return
    library = statistics.correlation(
        [float(o) for o, _ in pairs], [float(m) for _, m in pairs]
    )
    if not math.isclose(library**2, float(r2), rel_tol=1e-9):
        sys.exit(f"r2 {float(r2)!r} != statistics correlation squared")


def measures(pairs: Pairs, case: Case) -> dict[str, str]:
    """Return the measures over the matched pairs, by their definitions."""
    n = len(pairs)
    mean_o = sum(o for o, _ in pairs) / n
    mean_m = sum(m for _, m in pairs) / n
    squared_error = sum((m - o) ** 2 for o, m in pairs)
    soo = sum((o - mean_o) ** 2 for o, _ in pairs)
    smm = sum((m - mean_m) ** 2 for _, m in pairs)
    som = sum((o - mean_o) * (m - mean_m) for o, m in pairs)
    potential = sum((abs(m - mean_o) + abs(o - mean_o)) ** 2 for o, m in pairs)
    rmse = root(squared_error / n)
    r2 = None if n == 2 or soo == 0 or smm == 0 else som**2 / (soo * smm)
    cross_check(pairs, r2)
    has_index = case.has_scatter_index and mean_o > 0
    scatter = root(squared_error / n / mean_o**2) if has_index else None
    return {
        "n": str(n),
        "bias": fmt(sum(m - o for o, m in pairs) / n),
        "rmse": fmt(rmse),
        "r2": fmt(r2),
        "willmott": fmt(None if potential == 0 else 1 - squared_error / potential),
        "nash_sutcliffe": fmt(None if soo == 0 else 1 - squared_error / soo),
        "scatter_index": fmt(scatter),
    }


def generate(directory: Path) -> str:
    """Return the full golden text for the cases in directory."""
    lines: list[str] = []
    for name, case in CASES.items():
        observed, model = read_case(directory / f"{name}.csv")
        converted = [
            (t, None if v is None else v * case.scale + case.offset) for t, v in model
        ]
        found = measures(matched(observed, converted), case)
        lines += [f"{name} {key} {value}" for key, value in found.items()]
    return "\n".join(lines) + "\n"


def main() -> int:
    """Print the golden text, or check a committed copy of it."""
    parser = argparse.ArgumentParser(description="Expected measures of a model.")
    parser.add_argument("--check", metavar="FILE", type=Path)
    args = parser.parse_args()
    text = generate(Path(__file__).resolve().parent)
    if args.check is None:
        sys.stdout.write(text)
        return 0
    if args.check.read_text() != text:
        sys.stderr.write(f"{args.check} is out of date: rerun golden.py\n")
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
