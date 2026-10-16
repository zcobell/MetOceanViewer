#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell
#
# metocean-data writing into a pipe whose reader leaves early (`| head`):
# the run must end quietly with the code it would have had (0), not die of
# SIGPIPE (141) or report an error (docs/providers-design.md section 9.2).
#
#   epipe.sh <metocean-data> <input larger than a pipe buffer> <scratch dir>

set -u
cli="$1"
input="$2"
scratch="$3"
mkdir -p "${scratch}"
code_file="${scratch}/code"
err_file="${scratch}/stderr"
rm -f "${code_file}" "${err_file}"

# The output is far beyond the 64 KiB of a pipe, so the writer is still
# writing when head exits after its first bytes.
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
