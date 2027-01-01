#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell
#
# xvfb_run.sh <xvfb-run> <its options>... -- <program> <arguments>...
#
# Runs the program under xvfb-run and sends it SIGABRT when ctest ends a test at
# its timeout (TIMEOUT_SIGNAL_NAME SIGTERM; ctest knows no SIGABRT). ctest
# signals the process that it started, which is xvfb-run's shell: that would end
# alone, and the program be killed without a word on which case hung.
set -u

pid_file=$(mktemp)
trap 'rm -f "$pid_file"' EXIT
trap 'kill -ABRT "$(cat "$pid_file")" 2>/dev/null' TERM

count=$#
while [ "$count" -gt 0 ]; do
    argument=$1
    shift
    count=$((count - 1))
    if [ "$argument" = "--" ]; then
        # The program's process is this shell's, whose number it writes first.
        set -- "$@" sh -c 'echo $$ >"$0"; exec "$@"' "$pid_file"
    else
        set -- "$@" "$argument"
    fi
done

"$@" &
child=$!
# A trap ends the wait before the program does: then wait for that.
wait "$child"
status=$?
while kill -0 "$child" 2>/dev/null; do
    wait "$child"
    status=$?
done
exit "$status"
