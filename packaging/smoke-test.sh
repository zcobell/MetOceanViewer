#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell
#
# Smoke test of a package: unpacks or installs it the way a user would, then
# runs the packaged application's self-tests (src/ui/*self_test.cpp):
# --self-test (the maplibre plugin, QML imports, the SVG icon plugin, TLS,
# SQLite, the bundled fonts, the packaged proj.db, netCDF; no window or GL)
# and --self-test=render (one map frame and a chart's line drawn with GL;
# MOV_SMOKE_RENDER=0 skips it where there is no GL). It checks that the
# package carries the license notices (the application's and the bundled
# fonts') and registers .movs and, to open only, MetOceanViewer 4's .mvs. The
# AppImage also runs --self-test=keychain on a private Secret
# Service and must not need libsecret (QtKeychain dlopen()s it). Then it runs
# the packaged command-line tool, metocean-data, offline: --version, an
# unknown command (its exit status must come through), the compiled-in NDBC
# catalog, and a convert that needs the packaged proj.db. The version it prints
# must be the <v> of the package's name, a pre-release included.
#
#   packaging/smoke-test.sh MetOceanViewer-<v>-linux-x86_64.AppImage
#       on the xcb platform (under xvfb-run when there is no display; fails
#       if there is neither) and on the offscreen platform; the tool through
#       both of the AppImage's entry points (a first argument metocean-data,
#       and a link named metocean-data)
#   packaging/smoke-test.sh MetOceanViewer-<v>-macos-arm64.dmg
#       mounted read-only; also verifies the bundle's code signature
#   packaging/smoke-test.sh MetOceanViewer-<v>-windows-x64.exe
#       the installer (Git Bash), run silently as the current user into its
#       own default place. Checks that it is the user's alone: installed under
#       %LOCALAPPDATA%, not in administrative mode though asked for it, with
#       nothing in HKLM, the shared Start menu or PATH. Neither an install
#       nor an uninstall may go over a running program. A file that was in the
#       directory before the first install must survive it, and not the second.
#       Then uninstalls and checks that nothing is left. Refuses where
#       MetOceanViewer is installed.
#
# The macOS and Windows cases are UNVERIFIED until the package workflow runs
# them (docs/packaging.md).

set -euo pipefail

if [[ $# -ne 1 || ! -f "$1" ]]; then
  echo "usage: $0 <package>" >&2
  exit 2
fi
package="$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"
if [[ ! "$(basename "$1")" =~ ^MetOceanViewer-(.+)-(linux|macos|windows)- ]]; then
  echo "smoke-test: $1 is not named MetOceanViewer-<version>-<system>-..." >&2
  exit 2
fi
version="${BASH_REMATCH[1]}"
# The input of the convert check and the font notices, from the checkout
# this script is in.
checkout="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
fixtures="${checkout}/tests/fixtures/cli/utm15n"
font_notices="${checkout}/packaging/licenses/fonts"
[[ -f "${fixtures}/fort.61" ]] || { echo "smoke-test: no ${fixtures}/fort.61" >&2; exit 2; }
render="${MOV_SMOKE_RENDER:-1}"

# The package has to do with what it carries. Where Qt is installed for the
# build (GitHub's install-qt-action), the environment points at that one: on
# macOS the application would load its plugins, and with them a second Qt, and
# on Windows its DLLs would stand in for missing ones.
if [[ -n "${QT_ROOT_DIR:-}" ]]; then
  build_qt="${QT_ROOT_DIR}/bin"
  if command -v cygpath >/dev/null; then
    build_qt="$(cygpath -u "${build_qt}")"
  fi
  path=":${PATH}:"
  path="${path//":${build_qt}:"/:}"
  path="${path#:}"
  export PATH="${path%:}"
fi
unset QT_ROOT_DIR QT_PLUGIN_PATH QT_QPA_PLATFORM_PLUGIN_PATH QML_IMPORT_PATH QML2_IMPORT_PATH
work="$(mktemp -d)"
cleanup_steps=()
cleanup() {
  local step
  exec 3<&- # ends a metocean-data that check_keeps_off_a_running_program left
  for step in "${cleanup_steps[@]+"${cleanup_steps[@]}"}"; do
    eval "${step}" || true
  done
  rm -rf "${work}"
}
trap cleanup EXIT

fail() {
  echo "smoke-test: $*" >&2
  exit 1
}

# Runs <command...>, for 120 s at most: a program whose GUI thread is stuck in
# a graphics driver does not reach its own deadline. macOS has no timeout(1),
# but perl; Windows has another program of that name.
limited() {
  if timeout --version 2>/dev/null | grep -q GNU; then
    timeout --kill-after=10 120 "$@"
  else
    perl -e 'alarm shift; exec @ARGV or die "cannot run $ARGV[0]: $!\n"' 120 "$@"
  fi
}

# Runs <command...> --self-test[=render]; the output goes through a file
# because a Windows GUI-subsystem program has no console of its own.
run_self_test() {
  local mode="$1" status=0
  shift
  echo "--- $* ${mode}"
  limited "$@" "${mode}" >"${work}/self-test.log" 2>&1 || status=$?
  cat "${work}/self-test.log"
  [[ ${status} -eq 0 ]] || fail "${mode} failed (exit status ${status}; 124, 137 or 142: stopped after 120 s)"
}

# Both self-tests of <command...>.
self_tests() {
  run_self_test --self-test "$@"
  if [[ "${render}" == 1 ]]; then
    run_self_test --self-test=render "$@"
  fi
}

# --self-test=keychain of <command...> (a write, read and removal in the
# platform keychain) on a private Secret Service
# (tests/app/with_private_keyring.sh). Skipped, with a note, where that
# script's tools are missing (exit 4: the bare Ubuntu 22.04 run); a failure
# there instead when MOV_REQUIRE_PRIVATE_KEYRING=1.
keychain_self_test() {
  local status=0
  echo "--- $* --self-test=keychain (private Secret Service)"
  QT_QPA_PLATFORM=offscreen limited sh "${checkout}/tests/app/with_private_keyring.sh" "$@" --self-test=keychain \
    >"${work}/self-test.log" 2>&1 || status=$?
  cat "${work}/self-test.log"
  if [[ ${status} -eq 4 ]]; then
    echo "keychain self-test: skipped (no private Secret Service here)"
    return
  fi
  [[ ${status} -eq 0 ]] || fail "--self-test=keychain failed (exit status ${status})"
}

# The AppImage's link to libsecret and GLib: QtKeychain dlopen()s the host's
# libsecret, so the application must not need it (it starts where libsecret
# is missing), and the AppDir must carry neither libsecret nor GLib (an older
# bundled GLib breaks the host's libsecret; packaging/linux/appimage.cmake).
check_keychain_libraries() {
  (cd "${work}" && "${package}" --appimage-extract 'usr/bin/metoceanviewer' >/dev/null) ||
    fail "--appimage-extract of usr/bin/metoceanviewer failed"
  if command -v readelf >/dev/null; then
    # Not grep -q: it stops at the first match, and readelf's broken pipe would
    # then make the pipeline fail, as if nothing had matched.
    if readelf -d "${work}/squashfs-root/usr/bin/metoceanviewer" | grep 'NEEDED.*libsecret' >/dev/null; then
      fail "metoceanviewer has libsecret as NEEDED: it must be dlopen()ed only"
    fi
    echo "libsecret: not NEEDED by metoceanviewer"
  else
    echo "libsecret: NEEDED not checked (no readelf)"
  fi
  local pattern found
  local libraries=('usr/lib/libsecret*' 'usr/lib/libglib*' 'usr/lib/libgobject*' 'usr/lib/libgio*')
  for pattern in "${libraries[@]}"; do
    # A pattern that matches nothing is no error here.
    (cd "${work}" && "${package}" --appimage-extract "${pattern}" >/dev/null) || true
  done
  # shellcheck disable=SC2048  # unquoted on purpose: the patterns are globs
  found="$(cd "${work}/squashfs-root" && ls ${libraries[*]} 2>/dev/null | tr '\n' ' ' || true)"
  [[ -z ${found} ]] || fail "the AppDir carries ${found}: libsecret and GLib must come from the host"
  echo "AppDir libsecret/GLib: none"
}

# A path the program understands: Windows programs need a Windows path, and
# the installer case turns off Git Bash's own conversion (MSYS_NO_PATHCONV).
native_path() {
  if command -v cygpath >/dev/null; then
    cygpath -w "$1"
  else
    printf '%s' "$1"
  fi
}

# The notices a package must carry in its license directory <docdir>
# (docs/packaging.md, Notices): the application's license, QtKeychain's
# (static in the binary; its port's notice), and the bundled fonts' notices
# exactly as packaging/licenses/fonts/ in this checkout has them
# (cmake/Packaging.cmake installs them).
check_notices() {
  local notice
  [[ -s "$1/LICENSE" ]] || fail "no LICENSE in the package's license directory ($1)"
  [[ -s "$1/third-party/qtkeychain.txt" ]] ||
    fail "no third-party/qtkeychain.txt in the package's license directory ($1)"
  for notice in README.txt Inter-OFL-1.1.txt MaterialSymbols-Apache-2.0.txt; do
    cmp -s "${font_notices}/${notice}" "$1/third-party/fonts/${notice}" ||
      fail "third-party/fonts/${notice} in the package ($1) is missing or differs from ${font_notices}"
  done
  echo "notices: present in $1"
}

# Runs <command...> <arguments...> with its station catalog cache in the work
# directory (Linux: no cached catalog can stand in for the compiled-in one),
# its output in cli.out and cli.err (carriage returns removed), and its exit
# status in cli_status.
cli_status=0
run_cli() {
  cli_status=0
  # MOV_PROJ_DATA would override the packaged proj.db.
  env -u MOV_PROJ_DATA HOME="${work}/home" XDG_DATA_HOME="${work}/home/data" "$@" \
    >"${work}/cli.out.raw" 2>"${work}/cli.err.raw" || cli_status=$?
  tr -d '\r' <"${work}/cli.out.raw" >"${work}/cli.out"
  tr -d '\r' <"${work}/cli.err.raw" >"${work}/cli.err"
}

cli_fail() {
  echo "--- standard output" >&2
  head -n 20 "${work}/cli.out" >&2
  echo "--- standard error" >&2
  head -n 20 "${work}/cli.err" >&2
  fail "metocean-data: $*"
}

# The packaged metocean-data, run as <command...> (docs/cli.md), offline.
cli_tests() {
  echo "--- $* (metocean-data)"
  mkdir -p "${work}/home/data"

  run_cli "$@" --version
  [[ ${cli_status} -eq 0 ]] || cli_fail "--version: exit status ${cli_status}"
  grep -Fqx "metocean-data ${version}" "${work}/cli.out" ||
    cli_fail "--version did not print the version of the package's name, ${version}"
  cat "${work}/cli.out"

  # A usage error is exit 2: the exit status comes through any wrapper.
  run_cli "$@" no-such-command
  [[ ${cli_status} -eq 2 ]] || cli_fail "an unknown command: exit status ${cli_status}, expected 2"

  # The station snapshots are compiled in (Qt resources): NDBC's lists
  # hundreds of stations, among them 41002 (South Hatteras).
  run_cli "$@" stations list --provider ndbc --format csv
  [[ ${cli_status} -eq 0 ]] || cli_fail "stations list: exit status ${cli_status}"
  local stations
  stations="$(wc -l <"${work}/cli.out" | tr -d ' ')"
  [[ ${stations} -gt 100 ]] || cli_fail "stations list: ${stations} lines, expected over 100"
  grep -q '^41002,' "${work}/cli.out" || cli_fail "stations list: no NDBC station 41002"
  echo "stations list --provider ndbc: ${stations} lines"

  # convert from WGS 84 / UTM 15N needs PROJ's database. On Windows that can
  # only be the packaged proj.db; on Linux and macOS a static PROJ would fall
  # back to its built-in copy if the package's were missing (the ctest
  # cli_convert_packaged_proj_db_broken covers that). (500000 m, 3320000 m)
  # is 93 W, 30.01 N.
  cp "${fixtures}/fort.61" "${fixtures}/stations.csv" "${work}/"
  run_cli "$@" convert "$(native_path "${work}/fort.61")" \
    --station-file "$(native_path "${work}/stations.csv")" --kind elevation --crs EPSG:32615 \
    --cold-start 2010-01-01T00:00:00Z -o - --format json
  [[ ${cli_status} -eq 0 ]] || cli_fail "convert --crs EPSG:32615: exit status ${cli_status}"
  grep -Eq '"lon":-9[23](\.[0-9]+)?,"lat":30\.01' "${work}/cli.out" ||
    cli_fail "convert --crs EPSG:32615: not at 93 W, 30.01 N"
  echo "convert --crs EPSG:32615: passed"
}

# The files <file...> that tell the system of our file types (Info.plist, the
# MIME type, the desktop entry): each names the session's and MetOceanViewer
# 4's.
check_type_files() {
  local file
  for file in "$@"; do
    grep -Eq 'x-metoceanviewer-session|<string>movs</string>' "${file}" ||
      fail "${file} does not name the session's file type"
    grep -Eq 'x-metoceanviewer-legacy-session|<string>mvs</string>' "${file}" ||
      fail "${file} does not name the file type of MetOceanViewer 4's session"
  done
  echo "file types: .movs and .mvs"
}

# The file types as packaging/windows/installer.iss registers them for the
# current user, installed in <directory>: each line a key and the name or
# the text of a value in it.
registered_type() {
  cat <<EOF
HKCU\\Software\\Classes\\MetOceanViewer.Session|MetOceanViewer session
HKCU\\Software\\Classes\\MetOceanViewer.Session\\shell\\open\\command|"$1\\bin\\metoceanviewer.exe" "%1"
HKCU\\Software\\Classes\\.movs|MetOceanViewer.Session
HKCU\\Software\\Classes\\.movs\\OpenWithProgids|MetOceanViewer.Session
HKCU\\Software\\Classes\\MetOceanViewer.LegacySession|MetOceanViewer 4 session
HKCU\\Software\\Classes\\MetOceanViewer.LegacySession\\shell\\open\\command|"$1\\bin\\metoceanviewer.exe" "%1"
HKCU\\Software\\Classes\\.mvs\\OpenWithProgids|MetOceanViewer.LegacySession
EOF
}

legacy_type_key='HKCU\Software\Classes\.mvs\OpenWithProgids'

# Whether key $1 has a value with $2.
is_registered() {
  [[ "$(reg query "$1" 2>/dev/null)" == *"$2"* ]]
}

# Where the uninstaller registers itself, under HKCU or HKLM: the AppId of
# packaging/windows/installer.cmake and _is1.
uninstall_key='Software\Microsoft\Windows\CurrentVersion\Uninstall\io.github.zcobell.metoceanviewer_is1'

# The machine's and the user's PATH, as the registry has them.
path_variables() {
  reg query 'HKLM\SYSTEM\CurrentControlSet\Control\Session Manager\Environment' /v Path 2>/dev/null || true
  reg query 'HKCU\Environment' /v Path 2>/dev/null || true
}

# Runs the installer silently. /ALLUSERS asks for an install for all users,
# which it must not know. Its log says what it did.
run_installer() {
  "${package}" /VERYSILENT /SUPPRESSMSGBOXES /NORESTART /ALLUSERS "/LOG=$(cygpath -w "${work}/install.log")"
}
install_for_user() {
  local log="${work}/install.log"
  run_installer || fail "the installer failed (exit status $?)"
  grep -q 'Administrative install mode: No' "${log}" ||
    fail "the installer ran in administrative mode: $(grep -i 'install mode' "${log}" || echo 'no such line in its log')"
  [[ -f "${installed}/bin/metoceanviewer.exe" ]] || fail "not installed in ${installed}"
}

# The install is the user's alone: its uninstaller and its Start menu entry
# are the user's, and HKLM, the shared Start menu and PATH know nothing of it.
# (MetOceanViewer 4 may be in Program Files; it is not looked at.)
check_only_the_users() {
  is_registered "HKCU\\${uninstall_key}" "${native_installed}" || fail "no uninstaller registered for the user"
  [[ -f "$(cygpath -u "${APPDATA}")/${start_menu}/MetOceanViewer.lnk" ]] || fail "no Start menu entry of the user"
  [[ ! -e "$(cygpath -u "${ALLUSERSPROFILE}")/${start_menu}" ]] || fail "a Start menu entry for all users"
  local key
  for key in "${uninstall_key}" 'Software\Classes\.movs' 'Software\Classes\MetOceanViewer.Session' \
    'Software\Classes\MetOceanViewer.LegacySession'; do
    if reg query "HKLM\\${key}" >/dev/null 2>&1; then
      fail "the installer wrote HKLM\\${key}"
    fi
  done
  [[ "$(path_variables)" == "${paths_before}" ]] || fail "the installer changed PATH"
  echo "installed for the user alone: ${native_installed}"
}

# While metocean-data runs, neither the installer nor the uninstaller may touch
# anything. It runs until its output is read: a list longer than a pipe holds.
check_keeps_off_a_running_program() {
  local log="${work}/uninstall.log"
  exec 3< <("${installed}/bin/metocean-data.exe" stations list --provider usgs --format csv 2>/dev/null)
  IFS= read -r _ <&3 || fail "metocean-data printed nothing"
  if run_installer; then
    fail "the installer went over a running metocean-data"
  fi
  "${installed}/unins000.exe" /VERYSILENT /SUPPRESSMSGBOXES /NORESTART "/LOG=$(cygpath -w "${log}")" || true
  # It returns before it is done; its log says when.
  for _ in $(seq 60); do
    ! grep -q 'Log closed' "${log}" 2>/dev/null || break
    sleep 1
  done
  [[ -f "${installed}/unins000.exe" && -f "${installed}/bin/metoceanviewer.exe" ]] ||
    fail "the uninstaller went over a running metocean-data"
  exec 3<&-
  # The application has the same mutex. Not `tr | grep -q`, which stops at the
  # match: tr would then fail the pipe.
  grep -aqF MetOceanViewer.Running < <(tr -d '\000' <"${installed}/bin/metoceanviewer.exe") ||
    fail "metoceanviewer.exe does not name the mutex the installer looks for"
  echo "a running program: neither installed over nor uninstalled"
}

# What the uninstaller has left so far, one line each. Not the install directory
# itself: this test made it, before the installer, which leaves such a one.
left_by_the_uninstaller() {
  local key value
  find "${installed}" -mindepth 1 2>/dev/null | head -n 20 || true
  while IFS='|' read -r key value; do
    if is_registered "${key}" "${value}"; then
      echo "${key}: ${value}"
    fi
  done < <(registered_type "${native_installed}")
  if is_registered "HKCU\\${uninstall_key}" MetOceanViewer; then
    echo "HKCU\\${uninstall_key}"
  fi
  if [[ -e "$(cygpath -u "${APPDATA}")/${start_menu}" ]]; then
    echo "the Start menu entry"
  fi
}

# Makes the .mvs entry that an early test build of v5 left, for the
# installer to delete, and has the cleanup delete what of it was not there.
add_legacy_type() {
  local key added="'${legacy_type_key}' /v MetOceanViewer.Session"
  for key in "${legacy_type_key}" "${legacy_type_key%\\*}"; do
    reg query "${key}" >/dev/null 2>&1 || added="'${key}'"
  done
  cleanup_steps+=("reg delete ${added} /f >/dev/null 2>&1")
  reg add "${legacy_type_key}" /v MetOceanViewer.Session /f >/dev/null ||
    fail "reg add of ${legacy_type_key} failed"
}

case "${package}" in
  *.AppImage)
    chmod +x "${package}"
    # Without FUSE (containers, CI) the AppImage runtime extracts itself to a
    # temporary directory instead of mounting.
    export APPIMAGE_EXTRACT_AND_RUN=1
    if [[ -n "${DISPLAY:-}" ]]; then
      self_tests "${package}"
    elif command -v xvfb-run >/dev/null; then
      self_tests xvfb-run --auto-servernum --server-args="-screen 0 1280x800x24" "${package}"
    else
      fail "no display and no xvfb-run: cannot test the xcb platform"
    fi
    QT_QPA_PLATFORM=offscreen run_self_test --self-test "${package}"
    keychain_self_test "${package}"
    check_keychain_libraries
    # Only the license directory (the runtime takes one pattern).
    (cd "${work}" && "${package}" --appimage-extract 'usr/share/doc/metoceanviewer/*' >/dev/null) ||
      fail "--appimage-extract of usr/share/doc/metoceanviewer failed"
    check_notices "${work}/squashfs-root/usr/share/doc/metoceanviewer"
    for pattern in 'usr/share/mime/packages/*.xml' 'usr/share/applications/*.desktop'; do
      (cd "${work}" && "${package}" --appimage-extract "${pattern}" >/dev/null) ||
        fail "--appimage-extract of ${pattern} failed"
    done
    check_type_files "${work}"/squashfs-root/usr/share/mime/packages/*metoceanviewer.xml \
      "${work}"/squashfs-root/usr/share/applications/*.desktop
    # The tool: as the first argument, and through a link of its name (the
    # AppImage runtime passes the name it was started by in ARGV0).
    cli_tests "${package}" metocean-data
    mkdir "${work}/bin"
    ln -s "${package}" "${work}/bin/metocean-data"
    cli_tests "${work}/bin/metocean-data"
    ;;
  *.dmg)
    mkdir "${work}/volume"
    hdiutil attach -nobrowse -readonly -mountpoint "${work}/volume" "${package}" >/dev/null
    cleanup_steps+=("hdiutil detach '${work}/volume' >/dev/null")
    app="${work}/volume/MetOceanViewer.app"
    [[ -L "${work}/volume/Applications" ]] || fail "the DMG has no Applications link"
    codesign --verify --deep --strict --verbose=2 "${app}"
    codesign --verify --strict --verbose=2 "${app}/Contents/MacOS/metocean-data"
    self_tests "${app}/Contents/MacOS/MetOceanViewer"
    check_notices "${app}/Contents/Resources/licenses"
    check_type_files "${app}/Contents/Info.plist"
    cli_tests "${app}/Contents/MacOS/metocean-data"
    ;;
  *.exe)
    # Git Bash would rewrite the /SWITCHES as paths.
    export MSYS_NO_PATHCONV=1
    installed="$(cygpath -u "${LOCALAPPDATA}")/Programs/MetOceanViewer"
    native_installed="$(cygpath -w "${installed}")"
    start_menu='Microsoft/Windows/Start Menu/Programs/MetOceanViewer'
    # The test ends with an uninstall, which must not be of the tester's own.
    if [[ -e "${installed}" ]] || is_registered "HKCU\\${uninstall_key}" MetOceanViewer; then
      fail "MetOceanViewer is installed for this user (${native_installed}); uninstall it first"
    fi
    paths_before="$(path_variables)"
    add_legacy_type

    cleanup_steps+=("[[ ! -e '${installed}/unins000.exe' ]] ||
      '${installed}/unins000.exe' /VERYSILENT /SUPPRESSMSGBOXES /NORESTART")
    # A file of the user's, while this is no install of ours.
    mkdir -p "${installed}/bin"
    cleanup_steps+=("rm -f '${installed}/bin/old.txt'; rmdir '${installed}/bin' '${installed}' 2>/dev/null")
    touch "${installed}/bin/old.txt"
    install_for_user
    [[ -e "${installed}/bin/old.txt" ]] || fail "the first install deleted a file that was not ours"
    check_only_the_users
    while IFS='|' read -r key value; do
      is_registered "${key}" "${value}" || fail "the installer did not register ${key}: ${value}"
    done < <(registered_type "${native_installed}")
    if is_registered "${legacy_type_key}" MetOceanViewer.Session; then
      fail "the entry of an early test build is still there: ${legacy_type_key}"
    fi
    # MetOceanViewer 4 may have it.
    if [[ "$(reg query "${legacy_type_key%\\*}" /ve 2>/dev/null)" == *MetOceanViewer.LegacySession* ]]; then
      fail "the installer made itself the default program of .mvs"
    fi

    # MapLibre draws with OpenGL; opengl32sw.dll is Qt's software fallback,
    # which the render test uses (runners have no OpenGL driver). The MSVC
    # runtime is there as DLLs: its own installer asks for an administrator.
    for file in opengl32sw.dll msvcp140.dll vcruntime140.dll vcruntime140_1.dll; do
      [[ -f "${installed}/bin/${file}" ]] || fail "no ${file} beside the executable"
    done
    redist="$(find "${installed}" -iname 'vc*redist*' -print -quit)"
    [[ -z "${redist}" ]] || fail "the package carries the MSVC runtime's installer: ${redist}"

    QT_OPENGL=software self_tests "${installed}/bin/metoceanviewer.exe"
    check_notices "${installed}/share/doc/metoceanviewer"
    cli_tests "${installed}/bin/metocean-data.exe"

    check_keeps_off_a_running_program

    # An upgrade: finds the install by its AppId, and leaves no old file.
    install_for_user
    [[ ! -e "${installed}/bin/old.txt" ]] || fail "an upgrade left a file of the old version"

    # Uninstall. The uninstaller copies itself to a temporary file and returns
    # at once, so wait until nothing is left.
    "${installed}/unins000.exe" /VERYSILENT /SUPPRESSMSGBOXES /NORESTART
    for _ in $(seq 120); do
      left="$(left_by_the_uninstaller)"
      [[ -n "${left}" ]] || break
      sleep 1
    done
    [[ -z "${left}" ]] || fail "the uninstaller left, after 120 s: ${left}"
    ;;
  *)
    echo "smoke-test: unknown package type: ${package}" >&2
    exit 2
    ;;
esac
echo "smoke-test: $(basename "${package}") passed"
