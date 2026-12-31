#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell
#
# Run a command inside the MetOceanViewer dev container.
#
#   tools/dev/run.sh cmake --workflow --preset dev
#   tools/dev/run.sh                      # interactive shell
#   MOV_DEV_QT=1 tools/dev/run.sh ...     # make sure Qt is installed first
#   MOV_DEV_IMAGE=msvc tools/dev/run.sh cmake --workflow --preset dev-msvc-xwin
#                                         # Windows/MSVC cross-check image
#
# The repository is mounted at its host path and the command runs as the host
# uid/gid, so build trees and compile_commands.json are valid on both sides.
#
# The image is tagged with a hash of its inputs (Dockerfile, requirements.txt,
# tools/versions.env, the vcpkg baseline) and rebuilt when any of them change.
#
# Qt is installed with aqtinstall into ~/Qt on demand: when MOV_DEV_QT=1, or
# when an argument names a Qt preset (one whose name ends in "-qt", "tidy",
# whose gate covers the Qt layers, or a package-* preset). A stamp file records
# version, arch and modules; another version, or a module that is missing,
# reinstalls. Modules that are no longer in QT_MODULES stay: worktrees on
# different branches share the prefix, and an install under a running build
# breaks it. CI installs exactly QT_MODULES.
#
# MOV_DEV_IMAGE=appimage runs the command in the Ubuntu 22.04 image that
# builds the AppImage (tools/dev/appimage/Dockerfile) instead.
#
# Persistent state lives on the host:
#   ~/Qt                         Qt
#   ~/.cache/metoceanviewer-dev  ccache, vcpkg downloads + binary cache, $HOME
#
# Environment overrides: MOV_DEV_IMAGE, MOV_DEV_QT, MOV_QT_ROOT, MOV_DEV_CACHE,
# MOV_DOCKER_ARGS (extra `docker run` arguments).

set -euo pipefail

script_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
repo_root="$(cd "${script_dir}/../.." && pwd)"
versions_file="${repo_root}/tools/versions.env"

# Value of KEY in tools/versions.env (KEY=value, no quoting).
version_of() {
  local value
  value="$(sed -n "s/^$1=//p" "${versions_file}")"
  if [[ -z "${value}" ]]; then
    echo "run.sh: $1 missing from ${versions_file}" >&2
    exit 1
  fi
  printf '%s' "${value}"
}

vcpkg_commit="$(sed -n 's/.*"baseline": *"\([0-9a-f]*\)".*/\1/p' "${repo_root}/vcpkg-configuration.json")"
qt_version="$(version_of QT_VERSION)"
qt_arch=linux_gcc_64
read -r -a qt_modules <<<"$(version_of QT_MODULES)"
qt_root="${MOV_QT_ROOT:-${HOME}/Qt}"
qt_prefix="${qt_root}/${qt_version}/gcc_64"
cache_root="${MOV_DEV_CACHE:-${HOME}/.cache/metoceanviewer-dev}"

# MOV_DEV_IMAGE picks the image: "dev" (default, Ubuntu 24.04, mirrors CI) or
# "appimage" (Ubuntu 22.04 + a GCC release built from source; the AppImage build,
# see docs/packaging.md), or "msvc" (clang-cl + the MSVC STL/CRT and Windows SDK
# from xwin, plus Wine: the Windows cross-check, tools/dev/msvc). All share the
# caches and the Qt prefix below.
case "${MOV_DEV_IMAGE:-dev}" in
  dev) dockerfile="${script_dir}/Dockerfile" image_name=metoceanviewer-dev ;;
  appimage) dockerfile="${script_dir}/appimage/Dockerfile" image_name=metoceanviewer-appimage ;;
  msvc) dockerfile="${script_dir}/msvc/Dockerfile" image_name=metoceanviewer-msvc ;;
  *)
    echo "run.sh: MOV_DEV_IMAGE must be dev, appimage or msvc, not '${MOV_DEV_IMAGE}'" >&2
    exit 1
    ;;
esac

input_hash="$(cat "${dockerfile}" "${script_dir}/requirements.txt" "${versions_file}" \
  <(echo "${vcpkg_commit}") | sha256sum | cut -c1-12)"
image="${image_name}:${input_hash}"

if ! docker image inspect "${image}" >/dev/null 2>&1; then
  echo "run.sh: building ${image}" >&2
  # Each Dockerfile declares the build args it uses; Docker ignores the rest
  # (with a warning).
  docker build \
    --file "${dockerfile}" \
    --build-arg "UBUNTU_IMAGE=$(version_of UBUNTU_IMAGE)" \
    --build-arg "APPIMAGE_UBUNTU_IMAGE=$(version_of APPIMAGE_UBUNTU_IMAGE)" \
    --build-arg "APPIMAGE_GCC_VERSION=$(version_of APPIMAGE_GCC_VERSION)" \
    --build-arg "APPIMAGE_GCC_SHA256=$(version_of APPIMAGE_GCC_SHA256)" \
    --build-arg "GCC_VERSION=$(version_of GCC_VERSION)" \
    --build-arg "LLVM_VERSION=$(version_of LLVM_VERSION)" \
    --build-arg "LIBCXX_VERSION=$(version_of LIBCXX_VERSION)" \
    --build-arg "CMAKE_VERSION=$(version_of CMAKE_VERSION)" \
    --build-arg "CMAKE_SHA256=$(version_of CMAKE_SHA256)" \
    --build-arg "XWIN_VERSION=$(version_of XWIN_VERSION)" \
    --build-arg "XWIN_SHA256=$(version_of XWIN_SHA256)" \
    --build-arg "XWIN_CRT_VERSION=$(version_of XWIN_CRT_VERSION)" \
    --build-arg "XWIN_SDK_VERSION=$(version_of XWIN_SDK_VERSION)" \
    --build-arg "VCPKG_COMMIT=${vcpkg_commit}" \
    --tag "${image}" --tag "${image_name}:latest" \
    "${script_dir}"
fi

mkdir -p "${qt_root}" "${cache_root}"/{ccache,home,vcpkg/archives,vcpkg/downloads}

# Keep the caller's working directory when it is inside the (mounted) repo.
case "${PWD}" in
  "${repo_root}" | "${repo_root}"/*) workdir="${PWD}" ;;
  *) workdir="${repo_root}" ;;
esac

docker_args=(
  --rm
  --init
  --user "$(id -u):$(id -g)"
  --volume "${repo_root}:${repo_root}"
  --volume "${qt_root}:${qt_root}"
  --volume "${cache_root}/ccache:/cache/ccache"
  --volume "${cache_root}/vcpkg:/cache/vcpkg"
  --volume "${cache_root}/home:/cache/home"
  --workdir "${workdir}"
  --env HOME=/cache/home
  --env CCACHE_DIR=/cache/ccache
  --env CCACHE_MAXSIZE=10G
  --env VCPKG_DOWNLOADS=/cache/vcpkg/downloads
  --env VCPKG_DEFAULT_BINARY_CACHE=/cache/vcpkg/archives
  # Read by the Qt presets (CMAKE_PREFIX_PATH), as in CI (install-qt-action).
  --env "QT_ROOT_DIR=${qt_prefix}"
)
# In a git worktree `.git` is a file that points into the main repository's
# .git directory, which the repository mount above does not contain. Mount
# that common directory read-only and this worktree's own gitdir read-write,
# at their host paths, so git (and pre-commit) work inside the container.
if [[ -f "${repo_root}/.git" ]]; then
  git_common_dir="$(git -C "${repo_root}" rev-parse --path-format=absolute --git-common-dir)"
  worktree_git_dir="$(git -C "${repo_root}" rev-parse --path-format=absolute --git-dir)"
  docker_args+=(
    --volume "${git_common_dir}:${git_common_dir}:ro"
    --volume "${worktree_git_dir}:${worktree_git_dir}"
  )
fi
if [[ -t 0 && -t 1 ]]; then
  docker_args+=(--interactive --tty)
fi
# The live tests' opt-in, the optional USGS key and the Mapbox token
# (tests/support/include/mov/test/live.hpp, tests/providers/live_client.hpp,
# tests/ui/test_mapbox_live.cpp), so that
# `MOV_LIVE_API=1 tools/dev/run.sh ctest ... -L live` runs them, and the
# version a package is built for (the package presets). Passed by
# name only: the key's value never appears on docker's command line.
for name in MOV_LIVE_API MOV_USGS_API_KEY MOV_MAPBOX_TOKEN MOV_PRERELEASE MOV_RELEASE_BUILD; do
  if [[ -n "${!name+set}" ]]; then
    docker_args+=(--env "${name}")
  fi
done
if [[ -n "${MOV_DOCKER_ARGS:-}" ]]; then
  read -r -a extra <<<"${MOV_DOCKER_ARGS}"
  docker_args+=("${extra[@]}")
fi

needs_qt="${MOV_DEV_QT:-0}"
for arg in "$@"; do
  if [[ "${arg}" == *-qt || "${arg}" == --preset=*-qt || "${arg}" == tidy || "${arg}" == --preset=tidy ||
    "${arg}" == package-* || "${arg}" == --preset=package-* ]]; then
    needs_qt=1
  fi
done

# Whether the stamp $1 ("<version> <arch> <module>...") has the version and the
# arch of $2, and all of its modules.
installed_covers() {
  local -a installed wanted
  read -r -a installed <<<"$1"
  read -r -a wanted <<<"$2"
  [[ "${installed[*]:0:2}" == "${wanted[*]:0:2}" ]] || return 1
  local module
  for module in "${wanted[@]:2}"; do
    [[ " ${installed[*]:2} " == *" ${module} "* ]] || return 1
  done
}

install_qt() {
  local stamp="${qt_prefix}/.mov-qt-install"
  local wanted
  wanted="${qt_version} ${qt_arch} $(printf '%s\n' "${qt_modules[@]}" | sort | tr '\n' ' ')"
  local -a installed=() modules=("${qt_modules[@]}")
  # One installer at a time; a second caller waits, then sees the stamp.
  exec 9>"${qt_root}/.mov-qt-install.lock"
  flock 9
  if [[ -f "${stamp}" ]] && installed_covers "$(cat "${stamp}")" "${wanted}"; then
    # Release the lock: the docker run exec'd below would otherwise inherit
    # fd 9 and hold it for as long as its command runs.
    exec 9>&-
    return
  fi
  # aqt replaces what it installs and leaves the rest, so the modules of the
  # same Qt that another branch has installed stay, and stay in the stamp.
  if [[ -f "${stamp}" ]]; then
    read -r -a installed <"${stamp}" || true
    if [[ "${installed[*]:0:2}" == "${qt_version} ${qt_arch}" ]]; then
      mapfile -t modules < <(printf '%s\n' "${modules[@]}" "${installed[@]:2}" | sort -u)
    fi
  fi
  echo "run.sh: installing Qt ${qt_version} (${qt_arch}: ${modules[*]}) into ${qt_root}" >&2
  # --workdir /tmp: aqt writes aqtinstall.log into its working directory.
  docker run "${docker_args[@]}" --workdir /tmp "${image}" \
    aqt install-qt linux desktop "${qt_version}" "${qt_arch}" \
    --outputdir "${qt_root}" --modules "${modules[@]}"
  printf '%s' "${qt_version} ${qt_arch} ${modules[*]}" >"${stamp}"
  exec 9>&-
}

if [[ "${needs_qt}" == 1 ]]; then
  install_qt
fi

if [[ $# -eq 0 ]]; then
  set -- bash
fi
exec docker run "${docker_args[@]}" "${image}" "$@"
