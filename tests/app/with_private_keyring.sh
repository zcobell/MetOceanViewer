#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell
#
# Runs a command on a private D-Bus session bus (dbus-run-session), so the
# user's own bus and keyring are never reached:
#
#   with_private_keyring.sh <command> [args...]
#       gnome-keyring-daemon's secrets component on the bus, its login
#       keyring created and unlocked in a scratch home; the command runs
#       with MOV_TEST_PRIVATE_KEYRING=1 (tests/app/test_keychain_backend.cpp).
#   with_private_keyring.sh --no-secret-service <command> [args...]
#       a bus on which nothing owns org.freedesktop.secrets and nothing can
#       be activated; the command runs with MOV_TEST_NO_SECRET_SERVICE=1.
#
# Exits 4 (ctest's SKIP_RETURN_CODE for it, as Catch2's "all skipped") when
# dbus-run-session, dbus-send or gnome-keyring-daemon is missing, or the
# user has no passwd entry and nss_wrapper is not installed; exits 1 then
# instead when MOV_REQUIRE_PRIVATE_KEYRING=1 (CI's Linux jobs and the dev
# image set it, so the case cannot skip there unseen).
#
# The script runs itself in stages, named by its first argument: the
# outer one (no stage argument), then, with nss_wrapper, "--stage=nss",
# then, on the private bus, "--stage=bus".

set -eu

mode=keyring
stage=outer
case "${1:-}" in
  --stage=nss)
    stage=nss
    mode="$2"
    shift 2
    ;;
  --stage=bus)
    stage=bus
    mode="$2"
    shift 2
    ;;
  --no-secret-service)
    mode=no-secret-service
    shift
    ;;
esac

skip() {
  echo "with_private_keyring.sh: $1" >&2
  if [ "${MOV_REQUIRE_PRIVATE_KEYRING:-}" = 1 ]; then
    echo "with_private_keyring.sh: MOV_REQUIRE_PRIVATE_KEYRING=1: failed, not skipped" >&2
    exit 1
  fi
  exit 4
}

# Cleanup runs on every exit; a signal exits (130, 143), which runs it.
cleanup_dirs=""
keyring_pid=""
cleanup() {
  if [ -n "${keyring_pid}" ]; then
    kill "${keyring_pid}" 2>/dev/null || true
  fi
  for dir in ${cleanup_dirs}; do
    rm -rf "${dir}"
  done
}
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

scratch_dir() {
  mktemp -d "${TMPDIR:-/tmp}/mov-$1-XXXXXX"
}

# ---- outer: the tools, then nss_wrapper if the user has no passwd entry ----
if [ "${stage}" = outer ]; then
  tools="dbus-run-session dbus-send"
  if [ "${mode}" = keyring ]; then
    tools="${tools} gnome-keyring-daemon"
  fi
  for tool in ${tools}; do
    if ! command -v "${tool}" >/dev/null 2>&1; then
      skip "${tool} not found: skipped"
    fi
  done
  # dbus-daemon looks up the user's passwd entry. A container's user may
  # have none (tools/dev runs as the host's UID): nss_wrapper then supplies
  # one, for the daemons only.
  if ! getent passwd "$(id -u)" >/dev/null 2>&1; then
    wrapper=""
    for candidate in /usr/lib/*/libnss_wrapper.so /usr/lib/libnss_wrapper.so /usr/lib64/libnss_wrapper.so; do
      if [ -e "${candidate}" ]; then
        wrapper="${candidate}"
        break
      fi
    done
    if [ -z "${wrapper}" ]; then
      skip "no passwd entry and no nss_wrapper: skipped"
    fi
    nss_dir="$(scratch_dir nss)"
    cleanup_dirs="${nss_dir}"
    printf 'mov:x:%s:%s:mov:%s:/bin/sh\n' "$(id -u)" "$(id -g)" "${nss_dir}" >"${nss_dir}/passwd"
    printf 'mov:x:%s:\n' "$(id -g)" >"${nss_dir}/group"
    status=0
    LD_PRELOAD="${wrapper}${LD_PRELOAD:+:${LD_PRELOAD}}" \
      NSS_WRAPPER_PASSWD="${nss_dir}/passwd" NSS_WRAPPER_GROUP="${nss_dir}/group" \
      sh "$0" --stage=nss "${mode}" "$@" || status=$?
    exit "${status}"
  fi
  stage=nss
fi

# ---- nss: start the private bus, and run the bus stage on it ----------------
if [ "${stage}" = nss ]; then
  bus_args=""
  if [ "${mode}" = no-secret-service ]; then
    # A session bus without service directories: nothing can be activated,
    # so no Secret Service starts on demand.
    bus_dir="$(scratch_dir bus)"
    cleanup_dirs="${cleanup_dirs} ${bus_dir}"
    cat >"${bus_dir}/session.conf" <<EOF
<!DOCTYPE busconfig PUBLIC "-//freedesktop//DTD D-Bus Bus Configuration 1.0//EN"
 "http://www.freedesktop.org/standards/dbus/1.0/busconfig.dtd">
<busconfig>
  <type>session</type>
  <listen>unix:dir=${bus_dir}</listen>
  <auth>EXTERNAL</auth>
  <policy context="default">
    <allow send_destination="*" eavesdrop="true"/>
    <allow eavesdrop="true"/>
    <allow own="*"/>
  </policy>
</busconfig>
EOF
    bus_args="--config-file=${bus_dir}/session.conf"
  fi
  status=0
  # shellcheck disable=SC2086 # bus_args is one word or none
  dbus-run-session ${bus_args} -- sh "$0" --stage=bus "${mode}" "$@" || status=$?
  exit "${status}"
fi

# ---- bus: on the private bus ------------------------------------------------
bus_call() {
  dbus-send --session --print-reply --dest=org.freedesktop.DBus \
    /org/freedesktop/DBus "org.freedesktop.DBus.$1" ${2:+"$2"} 2>/dev/null
}
secrets_owned() {
  bus_call NameHasOwner string:org.freedesktop.secrets | grep -q 'boolean true'
}

scratch="$(scratch_dir keyring)"
cleanup_dirs="${cleanup_dirs} ${scratch}"
export HOME="${scratch}"
export XDG_DATA_HOME="${scratch}/data"
export XDG_CONFIG_HOME="${scratch}/config"
export XDG_CACHE_HOME="${scratch}/cache"
export XDG_RUNTIME_DIR="${scratch}/run"
mkdir -p "${XDG_DATA_HOME}" "${XDG_CONFIG_HOME}" "${XDG_CACHE_HOME}" "${XDG_RUNTIME_DIR}"
chmod 700 "${XDG_RUNTIME_DIR}"
# Nothing graphical: no prompt can appear, and no X11 autolaunch.
unset DISPLAY WAYLAND_DISPLAY

if [ "${mode}" = keyring ]; then
  # --unlock reads the login keyring's password from stdin (creating the
  # keyring if there is none), starts the daemon and prints its environment.
  # --foreground keeps it this script's child ($! is the pipeline's last
  # command), so cleanup can stop it.
  printf 'mov-test-password' |
    gnome-keyring-daemon --foreground --unlock --components=secrets \
      >"${scratch}/keyring.env" 2>"${scratch}/keyring.log" &
  keyring_pid=$!

  tries=0
  until secrets_owned; do
    tries=$((tries + 1))
    if [ "${tries}" -gt 100 ]; then
      echo "with_private_keyring.sh: gnome-keyring-daemon did not start" >&2
      cat "${scratch}/keyring.log" >&2
      exit 1
    fi
    sleep 0.1
  done
  # The Secret Service the test reaches is the daemon started here, not one
  # of a bus this script did not make.
  owner="$(bus_call GetConnectionUnixProcessID string:org.freedesktop.secrets |
    awk '/uint32/ { print $2 }')"
  if [ "${owner}" != "${keyring_pid}" ]; then
    echo "with_private_keyring.sh: org.freedesktop.secrets is owned by pid '${owner}', not by ${keyring_pid}" >&2
    exit 1
  fi
  test_env=MOV_TEST_PRIVATE_KEYRING=1
else
  if secrets_owned || bus_call ListActivatableNames | grep -q org.freedesktop.secrets; then
    echo "with_private_keyring.sh: a Secret Service is reachable on the private bus" >&2
    exit 1
  fi
  test_env=MOV_TEST_NO_SECRET_SERVICE=1
fi

# The test runs without nss_wrapper (the daemons needed it): an ASan build
# refuses a library preloaded ahead of its runtime.
if [ -n "${NSS_WRAPPER_PASSWD:-}" ]; then
  unset LD_PRELOAD NSS_WRAPPER_PASSWD NSS_WRAPPER_GROUP
fi
status=0
env "${test_env}" "$@" || status=$?
exit "${status}"
