#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell
#
# Runs a command against a Secret Service of its own: a private D-Bus
# session bus (dbus-run-session) with gnome-keyring-daemon's secrets
# component, its login keyring created and unlocked in a scratch home. The
# user's own bus and keyring are never reached. Sets
# MOV_TEST_PRIVATE_KEYRING=1 for tests/app/test_keychain_backend.cpp.
#
#   with_private_keyring.sh <command> [args...]
#
# Exits 4 (ctest's SKIP_RETURN_CODE for it, as Catch2's "all skipped") when
# dbus-run-session or gnome-keyring-daemon is missing, or the user has no
# passwd entry and nss_wrapper is not installed.

set -eu

for tool in dbus-run-session gnome-keyring-daemon; do
  if ! command -v "${tool}" >/dev/null 2>&1; then
    echo "with_private_keyring.sh: ${tool} not found: skipped" >&2
    exit 4
  fi
done

# dbus-daemon looks up the user's passwd entry. A container's user may have
# none (tools/dev runs as the host's UID): nss_wrapper then supplies one.
if ! getent passwd "$(id -u)" >/dev/null 2>&1 && [ -z "${NSS_WRAPPER_PASSWD:-}" ]; then
  wrapper=""
  for candidate in /usr/lib/*/libnss_wrapper.so /usr/lib/libnss_wrapper.so /usr/lib64/libnss_wrapper.so; do
    if [ -e "${candidate}" ]; then
      wrapper="${candidate}"
      break
    fi
  done
  if [ -z "${wrapper}" ]; then
    echo "with_private_keyring.sh: no passwd entry and no nss_wrapper: skipped" >&2
    exit 4
  fi
  nss_dir="$(mktemp -d "${TMPDIR:-/tmp}/mov-nss-XXXXXX")"
  printf 'mov:x:%s:%s:mov:%s:/bin/sh\n' "$(id -u)" "$(id -g)" "${nss_dir}" >"${nss_dir}/passwd"
  printf 'mov:x:%s:\n' "$(id -g)" >"${nss_dir}/group"
  # Run again with the wrapper; the scratch passwd goes when it ends.
  status=0
  LD_PRELOAD="${wrapper}${LD_PRELOAD:+:${LD_PRELOAD}}" \
    NSS_WRAPPER_PASSWD="${nss_dir}/passwd" NSS_WRAPPER_GROUP="${nss_dir}/group" \
    sh "$0" "$@" || status=$?
  rm -rf "${nss_dir}"
  exit "${status}"
fi

if [ -z "${MOV_PRIVATE_BUS:-}" ]; then
  # Re-run inside the private bus, which dbus-run-session tears down after.
  MOV_PRIVATE_BUS=1 exec dbus-run-session -- sh "$0" "$@"
fi

scratch="$(mktemp -d "${TMPDIR:-/tmp}/mov-keyring-XXXXXX")"
cleanup() {
  if [ -n "${keyring_pid:-}" ]; then
    kill "${keyring_pid}" 2>/dev/null || true
  fi
  rm -rf "${scratch}"
}
trap cleanup EXIT INT TERM

export HOME="${scratch}"
export XDG_DATA_HOME="${scratch}/data"
export XDG_CONFIG_HOME="${scratch}/config"
export XDG_CACHE_HOME="${scratch}/cache"
export XDG_RUNTIME_DIR="${scratch}/run"
mkdir -p "${XDG_DATA_HOME}" "${XDG_CONFIG_HOME}" "${XDG_CACHE_HOME}" "${XDG_RUNTIME_DIR}"
chmod 700 "${XDG_RUNTIME_DIR}"
# Nothing graphical: no prompt can appear, and no X11 autolaunch.
unset DISPLAY WAYLAND_DISPLAY

# --unlock reads the login keyring's password from stdin (creating the
# keyring if there is none), starts the daemon and prints its environment.
# --foreground keeps it a child of this script, so cleanup can stop it.
printf 'mov-test-password' |
  gnome-keyring-daemon --foreground --unlock --components=secrets \
    >"${scratch}/keyring.env" 2>"${scratch}/keyring.log" &
keyring_pid=$!

# The daemon owns org.freedesktop.secrets once it is ready.
tries=0
until dbus-send --session --print-reply --dest=org.freedesktop.DBus \
  /org/freedesktop/DBus org.freedesktop.DBus.NameHasOwner \
  string:org.freedesktop.secrets 2>/dev/null | grep -q 'boolean true'; do
  tries=$((tries + 1))
  if [ "${tries}" -gt 100 ]; then
    echo "with_private_keyring.sh: gnome-keyring-daemon did not start" >&2
    cat "${scratch}/keyring.log" >&2
    exit 1
  fi
  sleep 0.1
done

# The test runs without nss_wrapper (the daemons needed it): an ASan build
# refuses a library preloaded ahead of its runtime.
if [ -n "${NSS_WRAPPER_PASSWD:-}" ]; then
  unset LD_PRELOAD NSS_WRAPPER_PASSWD NSS_WRAPPER_GROUP
fi
MOV_TEST_PRIVATE_KEYRING=1 "$@"
