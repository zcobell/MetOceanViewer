#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell
#
# metocean-data writing into a pipe whose reader leaves early (`| head`):
# the run must end quietly with the code it would have had (0), not die of
# SIGPIPE (141) or report an error (docs/cli.md §7).
#
#   epipe.sh <metocean-data> <scratch dir>

set -u
cli="$1"
scratch="$2"
mkdir -p "${scratch}"
input="${scratch}/big.imeds"
code_file="${scratch}/code"
err_file="${scratch}/stderr"
rm -f "${code_file}" "${err_file}"

# Ten stations of a day of minutes: about 1 MB of CSV, far beyond the 64 KiB
# of a pipe, so the writer is still writing when head exits.
awk 'BEGIN {
  print "% IMEDS generic format"
  print "% year month day hour min sec value"
  print "MetOceanViewer    UTC    none    unknown"
  for (s = 1; s <= 10; s++) {
    printf "S%d    30.0    -90.0\n", s
    for (m = 0; m < 1440; m++) {
      printf "2020 01 01 %02d %02d 00 %.3f\n", int(m / 60), m % 60, m / 1000
    }
  }
}' >"${input}"

(
    "${cli}" convert "${input}" -o - --format csv --quiet 2>"${err_file}"
    echo $? >"${code_file}"
) | head -c 100 >/dev/null

code="$(cat "${code_file}")"
if [ "${code}" != "0" ]; then
    echo "exit code ${code}, expected 0" >&2
    cat "${err_file}" >&2
    exit 1
fi
if [ -s "${err_file}" ]; then
    echo "standard error is not empty:" >&2
    cat "${err_file}" >&2
    exit 1
fi
exit 0
