#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell
#
# Rebuilds the station catalog snapshots compiled into the program,
# data/stations/{noaa_coops,usgs,ndbc}.json (docs/cli.md section 4,
# docs/providers-design.md section 7), from the live provider APIs:
#
#   tools/update_station_snapshot.sh METOCEAN_DATA [coops|usgs|ndbc ...]
#
# METOCEAN_DATA is a metocean-data built with the Qt layers (for example
# build/dev-qt/src/cli/metocean-data). Without providers, all three are
# built. Each is built with `stations build` into a temporary file beside
# its snapshot, read back with `stations list --catalog`, and only then
# moved over the snapshot: a provider that fails leaves its snapshot as it
# was. Set MOV_USGS_API_KEY for the USGS build (many requests). Review the
# diff before committing.
#
# Exit status: 0 when every provider was rebuilt, 1 otherwise.

set -euo pipefail

if [[ $# -lt 1 ]]; then
    echo "usage: $0 METOCEAN_DATA [coops|usgs|ndbc ...]" >&2
    exit 2
fi
cli="$1"
shift
providers=("$@")
if [[ ${#providers[@]} -eq 0 ]]; then
    providers=(coops usgs ndbc)
fi

script_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
data_dir="$(cd "${script_dir}/.." && pwd)/data/stations"

snapshot_name() {
    case "$1" in
        coops) echo noaa_coops ;;
        usgs) echo usgs ;;
        ndbc) echo ndbc ;;
        *) return 1 ;;
    esac
}

tmp=""
trap 'rm -f "${tmp}"' EXIT

status=0
for provider in "${providers[@]}"; do
    if ! name="$(snapshot_name "${provider}")"; then
        echo "unknown provider: ${provider}" >&2
        status=1
        continue
    fi
    target="${data_dir}/${name}.json"
    # Trailing X's only: BSD mktemp replaces no others.
    tmp="$(mktemp "${data_dir}/.${name}.XXXXXX")"
    if "${cli}" stations build --provider "${provider}" -o "${tmp}" &&
        count="$("${cli}" stations list --provider "${provider}" --catalog "${tmp}" --format json |
            python3 -c 'import json, sys; print(len(json.load(sys.stdin)["stations"]))')" &&
        [[ "${count}" -gt 0 ]]; then
        chmod 644 "${tmp}"
        mv -f "${tmp}" "${target}"
        tmp=""
        echo "${name}.json: ${count} stations"
    else
        rm -f "${tmp}"
        tmp=""
        echo "${name}.json: not rebuilt" >&2
        status=1
    fi
done
exit "${status}"
