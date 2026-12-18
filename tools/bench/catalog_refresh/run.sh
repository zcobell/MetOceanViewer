#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell
#
# The G6 frame-hitch benchmark (docs/gui-design.md §4.5): for each way of
# serving the USGS catalog reply, starts serve_usgs_catalog.py and runs the
# hidden benchmark in tests/ui/bench_catalog_refresh.cpp RUNS times under
# xvfb-run (Mesa llvmpipe in the dev container). Prints the benchmark's JSON
# lines, each prefixed with the serving mode.
#
#   tools/bench/catalog_refresh/run.sh build/<dir>/tests/ui/mov_ui_tests [RUNS]
set -euo pipefail

exe=${1:?usage: run.sh <mov_ui_tests> [runs]}
runs=${2:-3}
here=$(cd "$(dirname "$0")" && pwd)
port=${MOV_BENCH_PORT:-18765}

for mode in "plain:" "gzip:--gzip" "paced:--gzip --rate 2000000"; do
  name=${mode%%:*}
  # shellcheck disable=SC2086 # the flags are words
  python3 "$here/serve_usgs_catalog.py" --port "$port" ${mode#*:} >"$exe.server.log" 2>&1 &
  server=$!
  trap 'kill $server 2>/dev/null || true' EXIT
  until grep -q '^ready' "$exe.server.log"; do
    kill -0 "$server"
    sleep 0.2
  done
  echo "{\"mode\":\"$name\",\"server\":\"$(cat "$exe.server.log")\"}"
  for _ in $(seq "$runs"); do
    MOV_BENCH_USGS_URL="http://127.0.0.1:$port" xvfb-run -a --server-args="-screen 0 1600x1000x24" "$exe" "[catalog-refresh]" 2>/dev/null |
      grep '^{' | sed "s/^/$name /"
  done
  kill "$server"
  wait "$server" 2>/dev/null || true
  trap - EXIT
done
rm -f "$exe.server.log"
