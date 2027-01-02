#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell
#
# Rebuilds the station catalog snapshots compiled into the program,
# data/stations/<token>.json.gz, one for each network (decision 44; docs/cli.md
# section 4, docs/providers-design.md section 7.1), from the live provider
# APIs:
#
#   tools/update_station_snapshot.sh [--force] METOCEAN_DATA [NETWORK ...]
#
# METOCEAN_DATA is a metocean-data built with the Qt layers (for example
# build/dev-qt/src/cli/metocean-data), and NETWORK a word that its `stations
# networks` lists, such as coops. Without one, all are built. Each is built
# with `stations build` into a temporary file beside its snapshot, read back
# with `stations list --catalog`, compressed with `gzip -n -9` (no name or
# time in the header, so with the same gzip the same catalog gives the same
# bytes) and only then moved over the snapshot: a provider that fails leaves
# its snapshot as it was. A build with fewer than half the snapshot's stations
# is refused (the app's refresh rule) unless --force.
# For each provider the script prints the old and new station counts, how
# many ids were added and removed, and the sizes. The USGS build is one
# large request; set MOV_USGS_API_KEY if USGS rate-limits it.
#
# Exit status: 0 when every provider was rebuilt, 1 otherwise.

set -euo pipefail
# Byte order for sort and comm alike.
export LC_ALL=C

force=0
if [[ "${1:-}" == "--force" ]]; then
    force=1
    shift
fi
if [[ $# -lt 1 ]]; then
    echo "usage: $0 [--force] METOCEAN_DATA [NETWORK ...]" >&2
    exit 2
fi
cli="$1"
shift
# A line for each network: its word, and the token that names its file.
networks="$("${cli}" stations networks)"
providers=("$@")
if [[ ${#providers[@]} -eq 0 ]]; then
    while read -r word _; do
        providers+=("${word}")
    done <<<"${networks}"
fi

script_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
data_dir="$(cd "${script_dir}/.." && pwd)/data/stations"

snapshot_name() {
    awk -v word="$1" '$1 == word { print $2; found = 1 } END { exit !found }' <<<"${networks}"
}

# Station ids of a catalog's text on standard input, sorted, one a line (its
# station lines start with {"id":"...").
station_ids() {
    sed -n 's/^{"id":"\([^"]*\)".*/\1/p' | sort
}

# The ids of the snapshot now in place: none when there is none, or when
# it does not inflate (a warning; the rebuild replaces it).
old_ids() {
    if [[ -f "$1" ]]; then
        local text
        if text="$(gzip -dc "$1" 2>/dev/null)"; then
            station_ids <<<"${text}"
        else
            echo "$(basename "$1"): does not inflate; counted as no snapshot" >&2
        fi
    fi
}

tmp=""
tmp_gz=""
trap 'rm -f "${tmp}" "${tmp_gz}"' EXIT

discard() {
    rm -f "${tmp}" "${tmp_gz}"
    tmp=""
    tmp_gz=""
}

status=0
for provider in "${providers[@]}"; do
    if ! name="$(snapshot_name "${provider}")"; then
        echo "unknown provider: ${provider}" >&2
        status=1
        continue
    fi
    target="${data_dir}/${name}.json.gz"
    # Trailing X's only: BSD mktemp replaces no others.
    tmp="$(mktemp "${data_dir}/.${name}.XXXXXX")"
    tmp_gz="$(mktemp "${data_dir}/.${name}.gz.XXXXXX")"
    if ! "${cli}" stations build --provider "${provider}" -o "${tmp}" ||
        ! count="$("${cli}" stations list --provider "${provider}" --catalog "${tmp}" --format json |
            python3 -c 'import json, sys; print(len(json.load(sys.stdin)["stations"]))')" ||
        [[ "${count}" -le 0 ]]; then
        discard
        echo "${name}.json.gz: not rebuilt" >&2
        status=1
        continue
    fi
    old="$(old_ids "${target}")"
    new="$(station_ids <"${tmp}")"
    old_count="$(grep -c . <<<"${old}" || true)"
    if [[ "${force}" -eq 0 && $((count * 2)) -lt "${old_count}" ]]; then
        discard
        echo "${name}.json.gz: not rebuilt: ${count} stations, under half of ${old_count} (--force to accept)" >&2
        status=1
        continue
    fi
    added="$(comm -13 <(echo "${old}") <(echo "${new}") | grep -c . || true)"
    removed="$(comm -23 <(echo "${old}") <(echo "${new}") | grep -c . || true)"
    gzip -n -9 -c "${tmp}" >"${tmp_gz}"
    plain_bytes="$(wc -c <"${tmp}" | tr -d ' ')"
    gz_bytes="$(wc -c <"${tmp_gz}" | tr -d ' ')"
    chmod 644 "${tmp_gz}"
    mv -f "${tmp_gz}" "${target}"
    tmp_gz=""
    discard
    echo "${name}.json.gz: ${old_count} -> ${count} stations (${added} added, ${removed} removed); ${plain_bytes} bytes, ${gz_bytes} gzipped"
done
exit "${status}"
