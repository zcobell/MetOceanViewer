# Packaging

**Status (2026-10-07):** the Linux AppImage is built and verified end to end
(in the dev environment: package build, tests, smoke tests on bare Ubuntu
22.04, Ubuntu 24.04, Fedora). The macOS DMG and the Windows installer
are implemented but **have never run**; the first beta is their test
([release-plan.md](release-plan.md) §6). Nothing is signed, by decision (plan §6.165).

How MetOceanViewer v5 becomes the release packages of plan §4: a DMG for
macOS 14+ on Apple Silicon, an installer for Windows 10
22H2+/11 on x64, and an AppImage for x86-64 Linux with glibc 2.35 or newer
(plan §6.24). Each package also carries the command-line tool
`metocean-data` (plan §6.48; [The command-line tool](#the-command-line-tool)).

| Platform | Package | Made by | Signing |
|---|---|---|---|
| macOS (arm64) | `MetOceanViewer-<v>-macos-arm64.dmg` | macdeployqt, CPack DragNDrop | Developer ID, hardened runtime; the DMG notarized and stapled |
| Windows (x64) | `MetOceanViewer-<v>-windows-x64.exe` (Inno Setup, for the user alone) | windeployqt, CPack INNOSETUP | Azure Artifact Signing (executables, DLLs, installer) |
| Linux (x86-64) | `MetOceanViewer-<v>-linux-x86_64.AppImage` | linuxdeploy and its Qt plugin, through CPack External | none |

Every signing step is in place and runs only when its secrets are set; without
them it is skipped with a notice and the packages are unsigned (see
[Signing](#signing) and [What the owner must do](#what-the-owner-must-do)).

## Pieces

| What | Where |
|---|---|
| Version, the single source of its numbers | `project(VERSION ...)` in `CMakeLists.txt` |
| What a build is of it (`dev`, `beta.1`, `none` for the release) | `MOV_PRERELEASE`, `cmake/Version.cmake` ([Version](#version)) |
| Release tags, the draft release | `tools/release.py`, tested by `tools/test_release.py` (hook `release-self-test`) |
| What users read before the first start | `packaging/first-start.md` ([The first start](#the-first-start)) |
| Identity (plan §6.19), install layout, install rules | `cmake/Packaging.cmake` |
| The same values for the C++ code | `cmake/app_identity.hpp.in` → `mov/ui/app_identity.hpp` |
| CPack configuration | `packaging/CMakeLists.txt`, `packaging/windows/installer.cmake` |
| Qt deployment, macOS and Windows | `packaging/deploy-qt.cmake` (run at install time) |
| AppImage | `packaging/linux/appimage.cmake`, `packaging/linux/apprun-hooks/` |
| Info.plist, entitlements, DMG layout, signing | `packaging/macos/` |
| VERSIONINFO, manifest, installer sections, the mutex the installer looks for | `packaging/windows/` |
| Icons, DMG background | `packaging/icons/`, `packaging/macos/dmg-background.png`, made by `tools/make_icons.py` |
| Qt's license texts | `packaging/licenses/qt/`, fetched by `tools/fetch_qt_licenses.py` |
| Fonts, their license texts | `src/ui/qml/design/fonts/` (resources of the binary; `SOURCES.txt` pins them), `packaging/licenses/fonts/`; the icon subset by `tools/subset_icons.py` |
| The Mapbox logo, its license text | `src/ui/qml/images/mapbox-logo.svg` (a resource of the binary), `packaging/licenses/mapbox/` |
| Self-test, smoke test | `src/ui/self_test.cpp`, `render_self_test.cpp`, `keychain_self_test.cpp` (`--self-test`), `packaging/smoke-test.sh` |
| CI | `.github/workflows/package.yml` |
| AppImage build image | `tools/dev/appimage/Dockerfile` |

## Version

`project(VERSION)` is numbers only. What a build is of that version says the
CMake cache variable `MOV_PRERELEASE`:

| `MOV_PRERELEASE` | `MOV_VERSION` | Built by |
|---|---|---|
| `dev`, the default, or empty | `5.0.0-dev` | anyone, from any commit |
| `dev+<commit>`, 7 digits of its hash | `5.0.0-dev+abc1234` | the workflow, without a tag |
| `alpha.<n>`, `beta.<n>`, `rc.<n>`, n from 1, of at most 9 digits | `5.0.0-beta.1` | the workflow, for the tag `v5.0.0-beta.1` |
| `none` | `5.0.0` | the workflow, for the tag `v5.0.0` |

`cmake/Version.cmake` checks it and joins the two. The package presets take it from the
environment variable of the same name, in which the workflow puts what
`tools/release.py version` says. So a beta is a tag, not a change of the source, and no
build calls itself 5.0.0 unless it is told to. The workflow also sets
`MOV_RELEASE_BUILD` for a tag; a development build then stops the configure. The commit
is given, never looked up, so a new commit rebuilds nothing. Only `version.cpp`, the
Windows resources and the package names depend on it.

| Where | 5.0.0-beta.1 shows as |
|---|---|
| `mov::core::version()`: the About box, `metocean-data --version`, User-Agent, exported files, sessions | `5.0.0-beta.1` |
| Package and source archive names, Inno Setup's `AppVersion` | `5.0.0-beta.1` |
| `VERSIONINFO`, the texts `FileVersion` and `ProductVersion` | `5.0.0-beta.1`, with the flag `VS_FF_PRERELEASE` |
| `VERSIONINFO`, the binary fields; the manifest's `assemblyIdentity` | `5.0.0.0`: numbers only |
| Info.plist, `CFBundleShortVersionString` and `CFBundleVersion` | `5.0.0`: Apple allows numbers and periods only, so Finder does not tell a beta from its release |

A development build shows its version in the same places, the `+` included: file names on
all three systems, Inno Setup and the User-Agent take it.

`mov::core::parse_version` reads the version of a tag, and orders 5.0.0-beta.2 <
5.0.0-beta.10 < 5.0.0-rc.1 < 5.0.0 as SemVer does. The update check asks GitHub for the
latest release, which is never a pre-release: someone on a beta is told of 5.0.0, but
not of the next beta. A development build has no place in that order
(`mov::core::DevelopmentBuild`, which `parse_running_version` reads): it may be older or newer than any
beta. It is told of a release of its own numbers or higher ones, and never of a pre-release. No program reads the version that a session or an exported file
names. The ctest `prerelease_version` checks the metadata files, and the smoke test
that `metocean-data --version` prints the version in the package's name. The ctests
`cli_version` and `package_version` hold the program and CPack to `MOV_VERSION`.

## Building packages locally

Each platform has a workflow preset: configure a RelWithDebInfo build with
the tests, build, run `ctest -LE gui`, and run `cpack`. Packages land in
`build/package-<platform>/packages/`; the split debug symbols stay in the
build tree (`src/ui/metoceanviewer.debug`, `MetOceanViewer.app.dSYM`,
`metoceanviewer.pdb`, and `src/cli/metocean-data.debug`, `.dSYM`, `.pdb`)
and the shipped binaries are stripped.

**Linux (AppImage).** Build it in the Ubuntu 22.04 image, not the dev image:
a binary needs at least the glibc it was linked against.

```sh
MOV_DEV_IMAGE=appimage tools/dev/run.sh cmake --workflow --preset package-linux
tools/dev/run.sh packaging/smoke-test.sh build/package-linux/packages/MetOceanViewer-5.0.0-dev-linux-x86_64.AppImage
```

The first run builds the image (a few minutes) and, in it, the vcpkg ports
and MapLibre (another compiler, so the dev image's binary cache does not
apply). The CPack step downloads linuxdeploy, its Qt plugin and the AppImage
runtime to `build/package-linux/_packaging-tools/` and checks their SHA-256.

Packages built here are development builds. For another version set the variable, on any platform, as in
`MOV_PRERELEASE=beta.1 MOV_DEV_IMAGE=appimage tools/dev/run.sh cmake --workflow --preset package-linux`.

**macOS (DMG).** *Unverified.* On a Mac with Xcode 16.2+ and the native setup
of `tools/dev/README.md` (vcpkg, Qt in `QT_ROOT_DIR`):

```sh
cmake --workflow --preset package-macos
packaging/smoke-test.sh build/package-macos/packages/MetOceanViewer-5.0.0-dev-macos-arm64.dmg
```

CPack runs the DMG layout script through Finder, so the first run asks for
permission to control Finder (System Settings, Privacy & Security,
Automation). Set the `APPLE_*` variables of [Local signing](#local-signing-macos)
to sign and notarize; without them the app is ad-hoc signed.

**Windows (installer).** *Unverified.* From a Visual Studio 2022
developer prompt with Inno Setup 6 installed, and Git Bash for the smoke test:

```sh
cmake --workflow --preset package-windows
packaging/smoke-test.sh build/package-windows/packages/MetOceanViewer-5.0.0-dev-windows-x64.exe
```

`cmake --install build/package-<platform> --prefix <dir>` gives the install
tree without packing it. On macOS and Windows it is the complete application;
on Linux it lacks Qt, which only linuxdeploy adds.

## The self-test and the smoke test

`metoceanviewer --self-test` checks, without a window, GL or the network,
that a package contains what the application loads at run time, prints one
line per check and exits non-zero if one fails:

- Qt Location loads the `maplibre` geoservices plugin (its path is printed)
  and its mapping engine: the plugin, the QMapLibre libraries and the Qt
  modules they need are deployed;
- the main window's QML compiles: every QML import is deployed, including
  MapLibre.Location, the one outside Qt (the station layers' `Style`); with
  `--self-test=render` the window is also shown, so its plugin loads;
- the window icon renders: Qt's SVG image plugin is deployed;
- a JPEG image is written and read back: Qt's JPEG image plugin, which decodes
  Mapbox's satellite tiles, is deployed;
- Qt's TLS backend works (the basemap is HTTPS) and Qt Sql has its SQLite
  driver (MapLibre's tile cache);
- Windows: the active code page is UTF-8, so the manifest is embedded;
- PROJ opened the packaged `proj.db` (its path is printed), or the one
  `MOV_PROJ_DATA` names (and it says so), and converts EPSG:26915. Any other
  database fails the check (see [PROJ data](#proj-data));
- the netCDF-C version.

`--self-test=render` runs those checks, then loads the main window with a
local one-color style and, in a window of its own, a chart's line, drawn by
the application's `LineLayer`. It passes when a map frame shows the color and
the other window shows one level line, halfway up and in the series' color (at
most 30 s). `--self-test` already fails on a package without `QtQuick.Shapes`;
this one shows that the line reaches the screen. It needs a display and GL: Xvfb
with Mesa on Linux, the runner's session on macOS, and Qt's `opengl32sw.dll`
on Windows (`QT_OPENGL=software`; the runners have no OpenGL driver).
It ends with a line `graphics:`, the graphics API that Qt Quick chose with the
driver's name and version. When a check failed, lines `log:` follow with what Qt
and MapLibre logged. Where the driver has no OpenGL 3.0 or does not compile
MapLibre's shaders (GLSL ES 3.00), it fails with the words that the main window then shows in the
map's place.

On Windows a self-test that crashes prints lines `crash:` with its stack to
standard error, each call as its module and the offset in it. With
`_NT_SYMBOL_PATH` naming the directory of the `.pdb` files, as the workflow sets
it, the function, file and line are there too.

`--self-test=keychain` runs the checks of `--self-test`, then writes a test
key to the platform keychain under the service
`io.github.zcobell.metoceanviewer.tests` (never the application's entries),
reads it back and removes it. It fails unless the keychain itself answered
each step within 20 s: the plain-text fallback is a failure, since it means
QtKeychain found no backend (on Linux, libsecret did not load or no Secret
Service was reached). It needs a keychain that answers without a prompt, so
ctest and the smoke test run it on Linux only, on a private Secret Service
(`tests/app/with_private_keyring.sh`).

On Windows the program has no console of its own (it is a GUI program):
with its output redirected (as the smoke test does) the output goes there;
otherwise `--self-test` attaches to the console of the shell that started it.
`cmd` does not wait for a GUI program, so take the exit status from
`start /wait metoceanviewer --self-test` or from PowerShell's
`Start-Process -Wait -PassThru`.

ctest runs the self-tests from the build tree (`metoceanviewer_self_test`,
`..._detects_missing_proj_db` and, on Linux, `..._keychain`, label `qt`;
`..._render`, label `gui`), and
the build stages the plugin and `proj.db` the way the packages do.
`packaging/smoke-test.sh <package>` installs or unpacks a package the way a
user would and runs both self-tests, each for 120 s at most, since a program
that hangs in a graphics driver does not reach its own 30 s:

- the AppImage on the xcb platform (under `xvfb-run` when there is no
  display; it fails if there is neither) and on the offscreen platform. It
  also runs `--self-test=keychain` on a private Secret Service (skipped, with
  a note, where `dbus-run-session` or `gnome-keyring-daemon` is missing, as
  on the bare Ubuntu 22.04 run; a failure instead with
  `MOV_REQUIRE_PRIVATE_KEYRING=1`, which the dev image and the Ubuntu 24.04
  run set), checks that `metoceanviewer` does not have libsecret as `NEEDED`
  (QtKeychain `dlopen()`s it, so the app starts where it is missing), and
  fails if the AppDir carries libsecret or GLib ([Runtime
  libraries](#runtime-libraries));
- the DMG mounted read-only, after checking its Applications link and the
  bundle's code signature;
- the installer run silently as the current user, into its own default place.
  It checks that the install is the user's alone: the files under
  `%LOCALAPPDATA%\Programs`, Inno Setup's log saying it was not in
  administrative mode (though the test passes `/ALLUSERS`), the uninstaller
  registered under `HKCU`, the Start menu entry in the user's own menu, and
  nothing new in `HKLM`, the shared Start menu or `PATH`. It checks the
  registry entries of `.movs` and `.mvs`, that the open command is the installed
  executable, that `opengl32sw.dll` and the MSVC runtime's DLLs are beside
  it, and that no `vc_redist` installer came along. While a `metocean-data`
  runs, neither the installer nor the uninstaller may touch anything. A file
  that was in the directory before the first install must survive it, and
  must go when the installer runs again, as an upgrade does. Then it
  uninstalls, and waits until the files, the entries and the Start menu
  entry are gone. It refuses to start where MetOceanViewer 5 is installed for
  the user, since it would remove it. A script cannot see a UAC prompt; the
  administrative mode in the log stands for it.

In each package it checks that `.movs` and MetOceanViewer 4's `.mvs` are
registered. On Windows it checks too that the installer does not become the
default program of `.mvs`, and first writes the `.mvs` entry that early test
builds left, which the installer must delete.

Then it runs the packaged `metocean-data` offline, through the AppImage's
two entry points (first argument, and a link named `metocean-data`), from
the mounted bundle and the installed tree: `--version`,
which must print the version in the package's file name;
an unknown command, whose exit status 2 must come through; `stations list
--provider ndbc`, which must list over 100 stations including 41002 from the
compiled-in snapshot (with `HOME` in the work directory, so no cached
catalog stands in for it on Linux); and a `convert --crs EPSG:32615`, which
needs a `proj.db` (on Windows only the packaged one exists) and must land at
93 W, 30.01 N; its input is `tests/fixtures/cli/utm15n/`, so the script runs
from a checkout. `MOV_PROJ_DATA` is cleared for these runs. On macOS it
also verifies the tool's own signature, and after the Windows uninstall that
`bin\metocean-data.exe` is gone.

`MOV_SMOKE_RENDER=0` skips the render test.

## Layout

| | Linux (AppDir `usr/`) | Windows (install dir) | macOS (`MetOceanViewer.app/Contents/`) |
|---|---|---|---|
| Executable | `bin/metoceanviewer` | `bin/metoceanviewer.exe` | `MacOS/MetOceanViewer` |
| Command-line tool | `bin/metocean-data` | `bin/metocean-data.exe` | `MacOS/metocean-data` |
| Qt, QMapLibre | `lib/` | `bin/` | `Frameworks/` |
| Qt plugins, `geoservices/` (maplibre) | `plugins/` | `plugins/` | `PlugIns/` |
| QML modules (MapLibre.Location too) | `qml/` | `qml/` | `Resources/qml/` (plugin binaries in `PlugIns/`) |
| `proj.db` | `share/metoceanviewer/proj/` | `share/metoceanviewer/proj/` | `Resources/proj/` |
| Licenses | `share/doc/metoceanviewer/` | `share/doc/metoceanviewer/` | `Resources/licenses/` |

### The command-line tool

`metocean-data` (`src/cli`, `docs/cli.md`) ships in every package, built with
the Qt layers (so `fetch` and `stations` work). `mov_install_app(metoceanviewer
TOOLS metocean-data)` (`src/ui/CMakeLists.txt`) installs it into the
application's executable directory, with the same RUNPATH or `LC_RPATH`, and
on Windows gives it a runtime dependency set of its own to collect the vcpkg
DLLs (vcpkg copies them beside each executable in the build tree, and one set
over both would find each DLL twice and fail). It needs nothing the application does not: Qt Core, Network (with its
TLS plugins) and Concurrent, netCDF, HDF5, PROJ. It is deployed with the
application anyway, so that is checked rather than assumed: macdeployqt and
windeployqt get it as an extra executable (`deploy-qt.cmake`), and
linuxdeploy as a second `--executable`.

Its station snapshots are compiled in (Qt resources of `mov_providers`), so
there is nothing to find. `proj.db` is found as the application finds it:
`main()` hands `mov::io::set_projection_data_dir` the directory
`MOV_APP_PROJ_DATA_DIR` relative to the executable's, when it holds a
`proj.db` ([PROJ data](#proj-data)). That is why the tool must sit beside the
application. The build tree stages `proj.db` for it too; the ctest
`cli_convert_packaged_proj_db` converts from a projected CRS without
`MOV_PROJ_DATA`, and `cli_convert_packaged_proj_db_broken` (not on Windows)
runs a hard link to the binary beside an empty `proj.db` and must fail,
which shows the packaged file is used even where PROJ has a copy built in.

- **AppImage.** An AppImage has one entry point, AppRun. The AppRun hook
  (`apprun-hooks/mov-runtime.sh.in`, step 3) execs `usr/bin/metocean-data`
  instead of the application when the first argument is `metocean-data`
  (dropped) or when `ARGV0`, which the AppImage runtime sets to the name it
  was started by, is `metocean-data`: the multi-call convention, so a link
  `metocean-data` to the AppImage on `PATH` is the tool. The hook's
  libstdc++ step runs first, so the tool gets the same runtime as the
  application. An extracted AppImage (`--appimage-extract`) runs it as
  `squashfs-root/AppRun metocean-data ...`.
- **macOS.** `Contents/MacOS/metocean-data`, a plain Mach-O beside the main
  executable, which Apple's bundle layout allows for helper tools. `sign.sh`
  signs it as nested code before the app (identifier
  `io.github.zcobell.metoceanviewer.metocean-data`, hardened runtime, no
  entitlements: it runs no QML, so it needs no JIT), and verifies it on its
  own after the app; the notarization of the DMG covers it. It is meant to
  read the bundle's `Resources/qt.conf` for its plugins (TLS): Core
  Foundation takes the enclosing `.app` as the main bundle of an executable
  in `Contents/MacOS` (unverified, like the rest of the macOS package).
- **Windows.** `bin\metocean-data.exe`, a console program, so unlike the
  application it writes to the console it is started from. The installer
  does not add `bin\` to `PATH`: that directory also holds Qt's and the
  vcpkg DLLs, which other programs searching `PATH` for a DLL of the same
  name would load. `docs/cli.md` shows how to call it. CI signs it with the
  other executables (the signing step names it beside the application).

### PROJ data

The vcpkg PROJ of the Linux and macOS builds is a static library that
carries a copy of `proj.db` inside it, and PROJ falls back to that copy when
it cannot open the database it is given. A build path is not compiled in
(vcpkg builds PROJ with `EMBED_PROJ_DATA_PATH=OFF`); the absolute paths left
in the binaries are source file names in third-party assertions.

The packages still ship `proj.db` and use exactly that file. The database is
then a plain file in the package: it can be inspected and replaced, and it is
the same on Windows, whose PROJ is a DLL. At startup the application
(`mov::ui::prepare_process()`) and metocean-data call
`mov::io::use_projection_data_dir_if_present` with the directory
`app_identity::proj_data_dir`, relative to the executable
(`../share/metoceanviewer/proj`, or `../Resources/proj` in the bundle); it
hands the directory to `mov::io::set_projection_data_dir` when it holds a
`proj.db`. **Behavior change in `mov::io`:** with a configured
directory (or `MOV_PROJ_DATA`), PROJ opens exactly `<dir>/proj.db`, and a
missing or broken file is `database_unavailable`. Before this change PROJ
could silently use its built-in copy. `mov::io::projection_database_path()`
reports the database in use, which the self-test compares with the packaged
directory. `tests/io/test_projection.cpp` and the ctest
`metoceanviewer_self_test_detects_missing_proj_db` pin the behavior; removing
`proj.db` from an unpacked AppImage makes `--self-test` fail. One CMake
variable sets both the relative path and the install destination, and the
build tree gets the same layout.

### Notices

The packages carry the GPL-3.0 `LICENSE` and, under `third-party/`:

- the license file vcpkg installed for every shipped port (`<port>.txt`),
  that is every installed port except those in `MOV_NON_RUNTIME_PORTS`
  (`cmake/Packaging.cmake`: the test framework and build helpers). The
  `maplibre-native-qt` one covers MapLibre's vendored code; `qtkeychain.txt`
  is QtKeychain's BSD-3-Clause `COPYING`, which its overlay port installs:
  QtKeychain is linked statically, so this is its only notice (the smoke
  test checks it is there);
- `qt/`: the license texts of the Qt modules shipped, at `QT_VERSION`
  (`packaging/licenses/qt/`; Qt's binaries carry none; refresh with
  `python3 tools/fetch_qt_licenses.py` after a Qt bump);
- `fonts/`: the licenses of the fonts compiled into the binary
  ([Fonts](#fonts)), which are separate works aggregated with the
  GPL-3.0-or-later program and keep their own licenses (plan §6.93):
  `README.txt`, which says so; `Inter-OFL-1.1.txt`, Inter's `LICENSE.txt` as
  released; and `MaterialSymbols-Apache-2.0.txt`, which
  `tools/subset_icons.py` writes: a notice that the icon font is a subset and
  of which upstream commit (Apache-2.0 §4(b)), then upstream's `LICENSE`
  (upstream has no `NOTICE` file, §4(d); the script fails if one appears).
  The smoke test compares the three with `packaging/licenses/fonts/`;
- in the AppImage, `usr/share/doc/<package>/copyright` of every Ubuntu
  library linuxdeploy bundled. The packaging script maps each library to its
  package (`dpkg-query --search`), adds missing files and fails on a library
  no package owns.

### Runtime libraries

netCDF-C, HDF5, PROJ and SQLite are static on Linux and macOS (vcpkg's
default triplets) and DLLs on Windows, where the install step collects them
with `install(RUNTIME_DEPENDENCY_SET)`. The MSVC runtime is installed
app-local (`InstallRequiredSystemLibraries`), so the installer does not run
`vc_redist`. Qt's SQL drivers other than SQLite (MapLibre's tile cache) are
dropped: their client libraries are not shipped.

QtKeychain is static on every platform (its overlay port forces it), so no
package ships it. On Linux it `dlopen()`s the system's `libsecret-1.so.0`
(and reaches KWallet over D-Bus): the app needs no libsecret of its own, and
without one it keeps the secrets in its owner-only fallback file
(docs/gui-design.md §4.12). The AppImage carries neither libsecret nor GLib
(GLib, GObject, GIO, GModule, GThread): `packaging/linux/appimage.cmake`
excludes them from both linuxdeploy runs, removes the GLib that the Qt plugin
bundles regardless (and libpcre and libffi, which only GLib needed), and
fails if one is in the finished AppDir. The host's
libsecret needs the host's libgio, which needs a GLib at least as new as
itself; the first AppImage built with QtKeychain bundled Ubuntu 22.04's GLib
2.72, so on Ubuntu 24.04 the `dlopen()` failed on undefined symbols and every
keychain call failed. GLib keeps its ABI, so the host's (2.72 or newer on
any system at the glibc floor) serves Qt and QtKeychain alike.

## Linux

**The glibc floor: 2.35.** The AppImage runs where glibc is 2.35 or newer:
Ubuntu 22.04+, Debian 12+, RHEL/Rocky/Alma 10, Fedora 36+. RHEL 9 has 2.34 and
is not covered. C++23 with GCC 14 is fixed; the floor was negotiable (owner,
2026-10-07: a newer Ubuntu is acceptable if 22.04 proves fragile; plan §6.24
records the decision). The build runs in an Ubuntu 22.04 image
(`tools/dev/appimage/Dockerfile`), because a binary needs at least the glibc
it was linked against, with a GCC 14 release, because 22.04's own GCC is 12.
Qt 6.11's Linux binaries need glibc 2.34, so Qt does not raise the floor.

Building on 24.04 instead would need no libstdc++ handling, but would raise
the floor to glibc 2.39 (Ubuntu 24.04, Debian 13, Fedora 40) and drop Ubuntu
22.04 and Debian 12. If the 22.04 route ever breaks, switch by running
`package-linux` in the dev image and setting `APPIMAGE_GLIBC_MAX=2.39`; the
hook then never fires, because the system libstdc++ is always new enough.

**The toolchain**, pinned in `tools/versions.env`, is all released software
fetched by URL and SHA-256, so the image can be rebuilt later:

- The compiler is GCC `APPIMAGE_GCC_VERSION` (14.4.0), built in the image's
  first stage from GNU's release tarball (`APPIMAGE_GCC_SHA256`; its GPG
  signature was checked when the pin was set) by 22.04's GCC 12. It is C and
  C++ only, without multilib or the sanitizer runtimes. Like Ubuntu's GCC it
  defaults to PIE, the strong stack protector, a build id and `--as-needed` (a
  specs edit). `cmake/MapLibre.cmake`'s run-time layout relies on
  `--as-needed`: without it QMapLibre lists Qt libraries it does not use,
  which the loader then cannot find. Unlike Ubuntu's, it does not default to
  `_FORTIFY_SOURCE`, `-fcf-protection` or `-fstack-clash-protection`; add them
  as flags if wanted (plan §6.20 leaves release hardening open). It lives in
  `/opt/gcc`, and its libstdc++ is first in the image's loader cache, so the
  tests run against the runtime the code was compiled for. The
  `ubuntu-toolchain-r/test` PPA was the first choice and was dropped: its
  `gcc-14` needs the PPA's newest runtime packages, at the time a GCC 16
  development snapshot, and the PPA expires superseded packages (Launchpad
  removes their files), so no pinned set survives an update. A source build
  adds about 8 minutes on 20 cores to a cold image build (an estimated 30-60
  minutes on CI's 4-core runners, not yet measured).
- The bundled runtime is conda-forge's `libstdcxx` of the same GCC release
  (`APPIMAGE_LIBSTDCXX_URL` and `APPIMAGE_LIBSTDCXX_SHA256`). It is built for
  glibc 2.17 and provides up to `GLIBCXX_3.4.33`. Its license files (GPL-3.0
  with the GCC Runtime Library Exception) ship in
  `share/doc/metoceanviewer/third-party/libstdc++/`. The CMake configure
  fails if the compiler is newer than this runtime (the URL names the GCC
  version), so the headers are never newer than the runtime. The packaging
  script fails unless the bundled copy provides the `GLIBCXX`/`CXXABI`
  versions the binaries need, needs no glibc above the floor and has no
  absolute RUNPATH. The log names it and what it provides.

**libstdc++.** The binaries GCC 14 makes need `GLIBCXX_3.4.32` and
`CXXABI_1.3.15`, which Ubuntu 22.04's libstdc++ (GCC 12, `3.4.30`) lacks.
Static libstdc++ is not an option: QMapLibre and the executable are separate
C++ shared objects that exchange standard-library types. The AppImage carries
the released libstdc++ above in `usr/optional/libstdc++/`. The AppRun hook
`apprun-hooks/mov-runtime.sh` finds the libstdc++ the loader would pick, in
the loader's order (`LD_LIBRARY_PATH`, then ldconfig's cache, then the usual
directories). It puts the bundled directory first on `LD_LIBRARY_PATH` only
when that copy lacks one of the symbol versions the binaries need. It never
does it the other way round: a bundled libstdc++ older than the system's would
break system libraries loaded into the process, such as Mesa's drivers.
libgcc_s is not bundled: the script checks that nothing needs a newer `GCC_`
symbol version than Ubuntu 22.04's (`APPIMAGE_LIBGCC_S_MAX`). When the hook
changes `LD_LIBRARY_PATH` it exports the caller's value as
`MOV_ORIG_LD_LIBRARY_PATH`. A program the application starts (none yet) should
get that back instead of the bundled path.

The hook also handles the Qt platform: the AppImage has the `xcb` and
`offscreen` platform plugins only. A `QT_QPA_PLATFORM` naming none of them
(`wayland`, set globally on some desktops) becomes `xcb`, which runs through
XWayland, and the original value is kept in `MOV_ORIG_QT_QPA_PLATFORM`.
linuxdeploy's Qt plugin adds a hook that sets the `gtk2` platform theme on
GNOME; Qt 6 has no such theme, so the script removes that hook.

Verified on 2026-10-07 with the AppImage built here. `--self-test` and
`--self-test=render` pass under Xvfb, and `--self-test` passes offscreen, on:

- bare `ubuntu:22.04` (glibc 2.35, libstdc++ `3.4.30`): the bundled
  libstdc++ is used;
- `ubuntu:24.04`, with the system libstdc++, and again with 22.04's
  libstdc++ first on `LD_LIBRARY_PATH`. The hook switches to the bundled
  copy; without the hook the process fails to load;
- `fedora:latest` (glibc 2.43): the system libstdc++ is used.

Also on 24.04, `QT_QPA_PLATFORM=wayland` is rewritten and the self-test passes.
The CI job repeats the 24.04 runs and the bare 22.04 run.

The AppImage's size on 2026-12-24: 79 MB, 251 MB unpacked. `QtQuick.Shapes`,
which draws the chart's lines, takes 0.7 MB unpacked and about 0.2 MB of the 79.
Qt Graphs, Qt Quick 3D and Qt Shader Tools are not in it.

**linuxdeploy.** `packaging/linux/appimage.cmake` is CPack's External
generator script. CPack stages the install tree with the prefix `/usr`, and
that staging directory is the AppDir. The script then:

1. downloads linuxdeploy, its Qt plugin and the AppImage runtime (release
   tags and SHA-256 in `tools/versions.env`; the runtime would otherwise be
   the moving `continuous` build);
2. gives the Qt plugin a view of Qt (a `qmake` wrapper with its own `qt.conf`)
   without the plugins whose libraries are not installed: the SQL drivers
   other than SQLite, and the NMEA position plugin (Qt Serial Port). The
   plugin otherwise copies every plugin of a type and fails on those;
3. deploys with linuxdeploy and its Qt plugin (`EXTRA_QT_MODULES=svg` for the
   SVG icon, the `offscreen` platform besides `xcb`), without making the
   AppImage yet;
4. checks the deployed AppDir. It fails on a binary that needs glibc above
   `APPIMAGE_GLIBC_MAX`, uses `GLIBC_PRIVATE`, has a RUNPATH or RPATH that
   does not start with `$ORIGIN`, or needs more of libgcc_s than Ubuntu 22.04
   has. It also collects the Ubuntu libraries' licenses;
5. bundles libstdc++ and configures the hook with the symbol versions the
   binaries need (the log names the bundled package version);
6. makes the AppImage: linuxdeploy again, which rewrites AppRun to source the
   hooks now present.

**What the system provides.** linuxdeploy leaves the graphics driver stack
(libGL, libEGL, libGLdispatch), X11/xcb, fontconfig, freetype, D-Bus and a few
others to the system, as its exclude list says; the packaging script adds GLib
([Runtime libraries](#runtime-libraries)). MapLibre and the application
therefore link `libGL.so.1`, which every system with OpenGL has, rather than
GLVND's `libOpenGL.so.0` (`OpenGL_GL_PREFERENCE=LEGACY` in the port and the
top-level `CMakeLists.txt`). The bare Ubuntu 22.04 smoke test found that
dependency. It installs only `xvfb xauth libgl1 libegl1 libgl1-mesa-dri
libfontconfig1 libxkbcommon-x11-0 libdbus-1-3 libssl3 libglib2.0-0`.

The desktop entry, the icons and the MIME type are installed under
`usr/share`, all named after the application id. A session (`.movs`) is
`application/x-metoceanviewer-session`, and one of MetOceanViewer 4 (`.mvs`)
`application/x-metoceanviewer-legacy-session`; the desktop entry names both. The file
comes as an argument. Desktop integrators (appimaged, Gear Lever) read them
from there.

To update linuxdeploy, its Qt plugin or the AppImage runtime, change
`LINUXDEPLOY_*` in `tools/versions.env` to a release tag and the SHA-256 of
its `x86_64` file. GitHub shows the digest on the release page, or run
`sha256sum` on the download.

## macOS

*Unverified: implemented to Apple's and Qt's documentation; not yet run.*

- **Info.plist** (`packaging/macos/Info.plist.in`): bundle id
  `io.github.zcobell.metoceanviewer`, name `MetOceanViewer`, version, icon,
  `LSMinimumSystemVersion` from `CMAKE_OSX_DEPLOYMENT_TARGET` (14.0; the
  configure fails without one), and the document types. `.movs` files are
  ours: exported as `io.github.zcobell.metoceanviewer.session`, which conforms
  to `public.data` only, with the handler rank Owner. MetOceanViewer 4's `.mvs`
  files are only opened: an imported type, `<id>.legacy-session`, with the role
  Viewer and the rank Alternate. Opening a document from
  Finder arrives as a `QFileOpenEvent`, not as an argument; `ui::FilesToOpen`
  takes both.
- **Deployment.** The install step puts the QMapLibre frameworks in
  `Contents/Frameworks` and the plugin in `Contents/PlugIns/geoservices`,
  then runs macdeployqt over the bundle with those as extra binaries, so the
  Qt they need (Qt Sql, Qt Location's private API) is deployed too. The map
  renders with Metal. The MapLibre.Location QML module (the station layers)
  is deployed with Qt's QML modules by `qt_deploy_qml_imports`, which finds
  it through the import path `mov_install_app` gives qmlimportscanner:
  `qmldir` in `Contents/Resources/qml/MapLibre/Location/`, the plugin dylib
  under `Contents/PlugIns/` with a symbolic link beside the `qmldir`, and the
  dylib among the modules macdeployqt rewrites. `deploy-qt.cmake` fails if
  it was not deployed.
- **DMG.** CPack DragNDrop with an `/Applications` link, the background
  `dmg-background.png` (made from its SVG) and the icon positions of
  `dmg-setup.applescript`, which runs through Finder. The background has the
  window's text: "Drag MetOceanViewer to Applications", and below the icons
  "macOS blocks the first start. Open it once, then: System Settings › Privacy
  & Security › Open Anyway". It is drawn as outlines; the SVG has the words as
  titles and says how to change them.
- **Checks and signing** (`packaging/macos/sign.sh`). Before CPack makes the
  image (`CPACK_PRE_BUILD_SCRIPTS`), the script fails on a Mach-O file in the
  bundle that needs a newer macOS than the deployment target (`minos` of
  `LC_BUILD_VERSION`) or has an absolute `LC_RPATH`. It then signs every
  Mach-O file inside out with the hardened runtime and a secure timestamp, and
  the app last with `entitlements.plist`. The only entitlement is
  `allow-jit`, for the QML JavaScript JIT. After the image is made
  (`CPACK_POST_BUILD_SCRIPTS`), the DMG is signed, notarized once with
  `notarytool submit --wait` (the submission covers the app inside), stapled
  and assessed with `spctl`. A rejected submission prints Apple's log. The app
  inside the DMG is not stapled; Gatekeeper looks its ticket up online.
- **Without an identity** the app gets an ad-hoc signature without the
  hardened runtime, whose library validation an ad-hoc signature cannot
  satisfy, and the DMG stays unsigned. Apple Silicon runs nothing unsigned,
  and a consistent ad-hoc signature lets Gatekeeper offer "Open Anyway"
  instead of calling the app damaged.

## Windows

*Unverified: implemented to Microsoft's, Qt's and Inno Setup's
documentation; not yet run.*

- **Executable metadata** (`packaging/windows/`): `VERSIONINFO` and the icon
  (`metoceanviewer.rc.in`), and an application manifest that MSVC merges into
  the embedded one. The manifest sets `activeCodePage` UTF-8, which netCDF-C
  4.9.3 needs for non-ASCII paths (`docs/core-design.md` §4.1, Paths; the
  self-test checks it), `longPathAware` (it also needs the system's
  `LongPathsEnabled` policy), `dpiAwareness` PerMonitorV2, and `supportedOS`
  Windows 10/11.
- **Deployment.** windeployqt runs over the installed executable and the
  QMapLibre DLLs. It keeps `opengl32sw.dll`, Qt's software OpenGL: MapLibre
  draws with OpenGL on Windows, and machines without an OpenGL 2 driver need
  the fallback, OpenGL 3.0 from Mesa 11, which compiles MapLibre's shaders. A driver
  between the two (OpenGL 2, without those shaders) gets no fallback from Qt: the main
  window says so in the map's place. `QT_OPENGL=software` in the environment makes Qt
  take the fallback. Never pass `--no-opengl-sw`. The install step warns if Qt has
  no `opengl32sw.dll`, and the smoke test requires it. Installing a Debug
  configuration fails: MapLibre is release-only.
- **The MSVC runtime** is copied beside the executable as DLLs
  (`cmake/Packaging.cmake`). windeployqt is told to leave out `vc_redist.exe`,
  Microsoft's installer of it, which would ask for an administrator.
- **Installer** (CPack INNOSETUP, set up in `packaging/windows/installer.cmake`;
  Inno Setup 6 is preinstalled on GitHub's Windows runners). It is the only
  Windows package, and it installs for the user alone (plan §6.166).
  `PrivilegesRequired=lowest` never asks for administrator rights, and
  without `PrivilegesRequiredOverridesAllowed` there is no choice of all
  users, in the dialog or by `/ALLUSERS`. What it writes is the user's own:

  | What | Where |
  |---|---|
  | The program | `%LOCALAPPDATA%\Programs\MetOceanViewer` (`{userpf}`) |
  | Desktop shortcut, if the user ticks it | their desktop (`{autodesktop}`) |
  | Start menu entry | `%APPDATA%\Microsoft\Windows\Start Menu\Programs\MetOceanViewer` (`{group}`) |
  | `.movs` and its ProgID `MetOceanViewer.Session` | `HKCU\Software\Classes` (`installer.iss`) |
  | The ProgID `MetOceanViewer.LegacySession`, under "Open with" of `.mvs` (`.mvs\OpenWithProgids`) | the same |
  | Uninstaller | `HKCU\Software\Microsoft\Windows\CurrentVersion\Uninstall` |

  It writes nothing to `HKLM`, Program Files or `PATH`. The ctest
  `windows_installer_script` has CPack write the Inno Setup script (which it
  does on Linux and macOS too) and checks it for this.
  A fixed `AppId` makes a new version replace
  the old one in place, and `[InstallDelete]` (`installer.iss`) clears
  `bin`, `plugins`, `qml` and `share` first, so no file of the old version stays behind.
  It does so only where our own uninstaller is registered for the directory: there is
  no page that asks where to install, but `/DIR=` can name any directory.
  Neither an upgrade nor an uninstall goes over a running program. The application and
  `metocean-data` each hold a mutex while they run (`running_mutex.cpp`), which the
  installer and the uninstaller look for (`AppMutex`): they ask the user to close the
  program, and when run silently they stop.
  It requires Windows 10 build 19045 (22H2) and offers to start the
  application. A session file is passed to the application as an
  argument. The installer never sets the default program of `.mvs`, which MetOceanViewer 4
  may have, and deletes the `.mvs` entry that early test builds of v5 made.
- **MetOceanViewer 4** in Program Files stays as it is: it has another
  installer, and removing it needs an administrator. The user removes it in
  Settings, Apps, if they want it gone.
- **Signing** (CI only, `azure/artifact-signing-action`). Before CPack runs,
  every binary the packages take that has no valid signature yet is signed
  in place: the executables (the application and `metocean-data`), the DLLs
  beside them, the vcpkg DLLs and plugins,
  and any unsigned Qt DLL. After CPack runs, the installer is signed. Then
  every installed `.exe` and `.dll`, and the installer, must carry a valid
  signature of our publisher, Microsoft or The Qt Company. Inno's
  uninstaller is not signed; that would need Inno's `SignTool` hook with a
  local signing tool.

## CI

`.github/workflows/package.yml` (*the macOS and Windows jobs are unverified*):

| Trigger | What happens |
|---|---|
| tag `v<x.y.z>`, or with `-alpha.<n>`, `-beta.<n>`, `-rc.<n>` | release build: cold, then the source archive, the checksums, attestations and a draft GitHub Release, a pre-release if the tag has a suffix. Any other `v*` tag stops before the builds |
| push to the branch `package-test` | a development build, `5.0.0-dev+<commit>`: the packages as workflow artifacts, kept for 14 days. Not signed, attested or released, and no job of it may write to the repository |
| manual run (Actions, Package, Run workflow) | the same. Also checks the bundled fonts against their upstream release. GitHub offers it once the workflow is on the default branch |

Download the packages from the run's page on GitHub (Actions, Package, the run, Artifacts), signed
in to GitHub; each comes in a zip file. A second push to `package-test` waits for the running one.

Nothing else runs by itself: the weekly and the pull request runs were taken out on 2026-12-29,
until the owner turns CI on.

The platforms do not wait for each other, so one that fails leaves the other two their packages.
In a development build the packages are also made when a test fails or does not compile, and
kept when the smoke test fails; the tests that did compile run (ctest has the others as "Not
Run"). The job is red all the same, and its logs are the artifact `logs-<platform>`. The build of a tag stops at the first failure.

Each platform job configures, builds and tests (`ctest -LE gui`) before any
secret is in its environment. It then packages, smoke-tests, and uploads the packages
and the split symbols (`symbols-<platform>`) as artifacts:

- **version** runs first: `tools/release.py version` checks the tag against
  `project(VERSION)` and gives the other jobs the version and `MOV_PRERELEASE`.
- **linux** builds in the Ubuntu 22.04 image through `tools/dev/run.sh`. It
  smoke-tests the AppImage on the Ubuntu 24.04 runner (the system
  libstdc++), again with Ubuntu 22.04's libstdc++ first on
  `LD_LIBRARY_PATH`, and in a bare `ubuntu:22.04` container (the glibc
  floor, the bundled libstdc++).
- **macos** (macos-15, Xcode 16.4) and **windows** (windows-2022) use the
  CI toolchains and share the build-test jobs' vcpkg caches.
- **files** (tags only) collects the packages, builds the [corresponding
  source](#corresponding-source) archive and writes `SHA256SUMS.txt` over all of them.
- **attest** (tags only) attests the build provenance of every one of these files
  (`actions/attest`). It alone may ask for an identity token, and it runs no code of the
  repository.
- **release** (tags only) alone may write releases. It runs `tools/release.py publish`:

  | The tag's release | What happens |
  |---|---|
  | none | a **draft** is made, for the owner to publish; its notes are [the first start](#the-first-start), then GitHub's generated ones |
  | a draft (a rerun) | its files are replaced, and it is marked as a pre-release or not, as the tag says |
  | published, without files | the files are added; nothing else changes. If its pre-release mark is not the tag's, the job fails and says which box to tick |
  | published, with files | the job fails and changes nothing |

  It refuses files that are not exactly those of the tag's version, and a tag that no longer
  names the commit they were built from: a draft's tag may move, but a repair of a published
  beta takes the next number. `SHA256SUMS.txt` goes up last, so a release that has it is
  whole. After an upload that broke off, run the job again; if the release is published,
  delete the files it has on its page first.

**Release builds are cold.** A tag build restores no cache: vcpkg's binary
cache is off (`VCPKG_BINARY_SOURCES=clear`), ccache and sccache are off, Qt is
downloaded, and the Linux container starts with an empty `HOME`. A release
therefore depends only on pinned sources, not on what an earlier build left
behind. Allow 30-60 minutes per job for MapLibre; the Linux job also builds
GCC in its image on every run (not measured on CI yet). Other runs use the
caches; the Linux job caches Qt along with vcpkg and ccache. Each job saves the ports it has built also
when it fails later, so the next run does not build them again. The first run of a branch finds no
cache; each job may take up to 350 minutes.

**Provenance.** Check any file of a release with
`gh attestation verify <file> --repo zcobell/MetOceanViewer`.

**Symbols.** The `symbols-*` artifacts hold what the stripped binaries lack,
for the application and for `metocean-data`: the `.debug` files (Linux;
matched by their build ids), the `.dSYM` bundles and the `.pdb` files. Keep the release's ones to read crash reports.

## Corresponding source

GPL-3.0 §6 (plan §6.29): every GitHub Release carries
`MetOceanViewer-<v>-sources.tar.xz`, made by the `files` job with
`tools/source_archive.py` and covered by `SHA256SUMS.txt`. Its `SOURCES.md`
lists the contents:

| Included | What |
|---|---|
| `metoceanviewer/` | this repository at the tag (`git archive`), without the legacy v4 trees no v5 package contains |
| `vcpkg/downloads/`, `vcpkg/ports/`, `vcpkg/BASELINE` | the source archives and recipes of the vcpkg ports at the pinned baseline (`vcpkg install --only-downloads`), an overlay port's recipe where there is one (netCDF-C, with its patches): netCDF-C, HDF5, libaec, PROJ, SQLite, zlib, nlohmann-json, tinyxml2 (and Catch2, used only by tests) |
| `maplibre-native-qt/` | MapLibre Native Qt at the overlay port's commit, with the submodules the port builds |
| `qtkeychain/` | the QtKeychain release archive the overlay port builds (statically linked into the app), its SHA-512 checked |
| `qt/` | the source archives of the Qt modules the packages ship (qtbase, qtdeclarative, qtlocation, qtpositioning, qtsvg), from Qt's online repository, checked against `packaging/sources/qt-sources.sha256` |

| Referenced (URL and checksum, or package and version) | Why not copied |
|---|---|
| GCC (the AppImage's bundled libstdc++ and its compiler) | under the GCC Runtime Library Exception; the release tarball's URL and SHA-256 are in `tools/versions.env` |
| ICU 73 (inside Qt's Linux binaries) | permissive (Unicode license) |
| The AppImage runtime | permissive (MIT) |
| The Ubuntu 22.04 packages whose libraries the AppImage bundles | listed with source package and version (the packaging script writes `<AppImage>.ubuntu-sources.md`; the `files` job appends it to `SOURCES.md`, and it is a release asset too); Ubuntu keeps them at `launchpad.net/ubuntu/+source/...` |
| The MSVC runtime of the Windows packages | Microsoft's redistributable binaries, no source |

Size: about 230 MB. MapLibre's test and render-test data and documents
vendored in it (about 400 MB, mostly images and tile databases) are left out:
the build does not use them, and they are upstream at the pinned commits
(`MAPLIBRE_LEFT_OUT` in the script, listed in `SOURCES.md`).

Locally, with vcpkg at the baseline (the dev image's): `tools/dev/run.sh
python3 tools/source_archive.py --output-dir build/sources --work-dir build`.

## Signing

### Secrets

The signing secrets belong in the GitHub Environment `release`, which only
tag builds use (Settings, Environments; see the owner's steps below). A
missing one disables the step that needs it, with a notice in the run
summary. With the repository variable `MOV_REQUIRE_SIGNING` set to `true`
(Settings, Secrets and variables, Actions, Variables), a tag build fails
instead.

| Secret | What |
|---|---|
| `APPLE_CERTIFICATE_P12_BASE64` | The Developer ID Application certificate with its private key, exported from Keychain Access as `.p12`, base64 (`base64 -i cert.p12`) |
| `APPLE_CERTIFICATE_PASSWORD` | The `.p12` export password |
| `APPLE_SIGNING_IDENTITY` | `Developer ID Application: <name> (<team id>)` (`security find-identity -v -p codesigning`) |
| `APPLE_API_KEY_P8_BASE64` | An App Store Connect API key (Users and Access, Integrations, Team Keys; role Developer), the `.p8` file, base64 |
| `APPLE_API_KEY_ID` | That key's id |
| `APPLE_API_ISSUER_ID` | The issuer id shown above the team keys |
| `AZURE_TENANT_ID` | Tenant of the app registration that may sign |
| `AZURE_CLIENT_ID` | That app registration's client id |
| `AZURE_CLIENT_SECRET` | A client secret of it |
| `AZURE_SIGNING_ENDPOINT` | The signing account's regional endpoint, e.g. `https://eus.codesigning.azure.net/` |
| `AZURE_SIGNING_ACCOUNT` | The Artifact Signing account name |
| `AZURE_CERTIFICATE_PROFILE` | The certificate profile name (Public Trust) |

The macOS signing setup imports the certificate into a temporary keychain,
with the private key not extractable and usable by `codesign` only. It writes
the API key with mode 0600 and removes both after packaging. The Azure app
registration needs the Certificate Profile Signer role on the certificate
profile ("Trusted Signing Certificate Profile Signer" before the service was
renamed).

### Local signing (macOS)

`packaging/macos/sign.sh` reads the same values from the environment:
`APPLE_SIGNING_IDENTITY` (and optionally `APPLE_KEYCHAIN`), and for
notarization `APPLE_API_KEY_PATH` (the `.p8` file), `APPLE_API_KEY_ID` and
`APPLE_API_ISSUER_ID`. Export them before `cmake --workflow --preset
package-macos`.

## What the owner must do

1. **First run.** A push to `package-test` ([release-plan.md](release-plan.md) §6):
   `git push origin v5:package-test`. A manual run needs the workflow on the default branch, which
   `master` does not have. The macOS and Windows jobs have never run.
2. **Signing: none** (plan §6.165). The steps for it stay in the workflow and skip themselves
   without the secrets above.
3. **Windows.** Before a release, run `mov_io_netcdf_tests` once on a real Windows. HDF5
   does not run under Wine (`tools/dev/README.md`), so there the tests skip, and
   the code that asks HDF5 for a new file's bytes (`src/io/netcdf/image.cpp`) has
   never run on Windows. If netCDF and the application each had their own HDF5,
   that code would find no file and every netCDF export would fail.
4. **The `release` environment and tags.** GitHub creates the environment on
   its first use. Protect it (Settings, Environments, `release`): under
   deployment branches and tags allow only tags matching `v*`, and optionally
   require a reviewer. Add a tag ruleset (Settings, Rules, Rulesets) that lets
   only maintainers create, update or delete `v*` tags.
5. **MapLibre source archive.** Publish the pinned maplibre-native-qt tree with
   its submodules as a release asset, so the vcpkg port no longer depends on
   about 30 shallow git fetches (`tools/dev/README.md`, MapLibre Native Qt).
6. **AppStream metainfo.** Add `usr/share/metainfo/<app id>.metainfo.xml`
   (description, screenshots) when there is something to publish;
   `appimagetool` warns until then.
7. **Releasing.** Push `v<project(VERSION)>`, or that with a pre-release (the
   workflow checks it first), review the draft release, and publish it.

## Keep in sync

Values repeated across files; change them together.

| Value | Where |
|---|---|
| Application id `io.github.zcobell.metoceanviewer` | `cmake/Packaging.cmake` (`MOV_APP_ID`: Info.plist, manifest, `app_identity.hpp`, Inno `AppId`), the uninstaller's registry key `<id>_is1` in `installer.iss` and `smoke-test.sh`, the file names `packaging/linux/<id>.desktop` and `<id>.xml`, the `Icon=` line of the `.desktop` file and the `<icon>` of the MIME file |
| Session file type `.movs` | Info.plist (`UTExportedTypeDeclarations`, `<id>.session`), `packaging/windows/installer.iss` (ProgID `MetOceanViewer.Session`), `packaging/smoke-test.sh` (the registry entries it checks), `packaging/linux/<id>.xml` (`application/x-metoceanviewer-session`) and the `.desktop` `MimeType=` |
| MetOceanViewer 4's `.mvs` | the same files: `UTImportedTypeDeclarations` (`<id>.legacy-session`), the ProgID `MetOceanViewer.LegacySession`, `application/x-metoceanviewer-legacy-session` |
| The mutex `MetOceanViewer.Running` | `packaging/windows/running_mutex.cpp`, `AppMutex` in `installer.cmake` (the ctest `windows_installer_script` compares them), `smoke-test.sh` |
| The names of a release's files | `packaging/CMakeLists.txt`, `packaging/linux/appimage.cmake`, `tools/source_archive.py`, and `files_of` in `tools/release.py`, which refuses any other |
| Install layout | `cmake/Packaging.cmake` (`MOV_INSTALL_*`, `MOV_APP_PROJ_DATA_DIR`); repeated in the layout table above, `installer.iss` (`{app}\bin`, `plugins`, `qml`), `appimage.cmake` (`usr/plugins/geoservices`, `usr/qml/MapLibre/Location`, `usr/share/...`) and `smoke-test.sh` (`bin/metoceanviewer.exe`, `MetOceanViewer.app`) |
| The forms of a version | `cmake/Version.cmake`, `mov::core::parse_running_version`, `TAG` and `print_version` in `tools/release.py` |
| Command-line tool name `metocean-data` | the target (`src/cli/CMakeLists.txt`), `TOOLS` in `src/ui/CMakeLists.txt`, the AppRun hook (`apprun-hooks/mov-runtime.sh.in`), `smoke-test.sh`, the symbol artifacts and signing root in `package.yml`, `docs/cli.md` |
| DMG window geometry | `packaging/macos/dmg-setup.applescript` (window bounds, icon positions) and `dmg-background.svg` (660 x 400, arrow between the icons, text clear of them and their names) |
| How macOS opens the application the first time | `packaging/first-start.md`, the same text in `README.md` (`tools/test_release.py` compares them), and the text in `dmg-background.svg` |
| Bare Ubuntu 22.04 package list | `package.yml` (smoke test) and the list under [Linux](#linux) |
| `lukka/get-cmake` pin | `ci.yml` and `package.yml` |
| Qt license texts | `packaging/licenses/qt/` follows `QT_VERSION` (`tools/fetch_qt_licenses.py`) |
| Fonts | `src/ui/qml/design/fonts/SOURCES.txt` pins every font file and license text by SHA-256; the icon subset, `Icons.qml` and `MaterialSymbols-Apache-2.0.txt` follow `icons.txt` and those pins (`tools/subset_icons.py`; the pre-commit hook `icon-font` checks). The fontTools version is `FONTTOOLS` in the script, pinned equal in `tools/dev/requirements.txt` and both hooks' `additional_dependencies` (the self-test checks). `MOV_BUNDLED_FONTS` (`src/ui/CMakeLists.txt`) lists the files in `src/ui/qml/design/fonts/` |
| Qt source archives | `packaging/sources/qt-sources.sha256` follows `QT_VERSION` and the Qt modules the packages ship (Qt's online repository, `qt6_<version>_unix_line_endings_src`) |
| Icons | `packaging/icons/`, `packaging/macos/dmg-background.png` follow their SVGs (`tools/make_icons.py`; the pre-commit hook `icons` checks) |
| AppImage toolchain | `tools/versions.env` (`APPIMAGE_*`, `LINUXDEPLOY_*`), read by `tools/dev/run.sh` and `packaging/CMakeLists.txt`; `APPIMAGE_GCC_VERSION` and the GCC version in `APPIMAGE_LIBSTDCXX_URL` move together (the runtime may be newer, never older) |

## Icons

`tools/make_icons.py` renders the placeholder icon
`src/ui/qml/images/app-icon.svg` into `packaging/icons/metoceanviewer.icns`
(macOS), `metoceanviewer.ico` (Windows) and `hicolor/<n>x<n>.png` (Linux),
and `packaging/macos/dmg-background.svg` into its PNG. It uses rsvg-convert
and writes the ICNS and ICO containers itself, so the output depends only on
librsvg's version: Ubuntu 24.04's, in the dev image and in CI's pre-commit
job, which runs the `icons` hook (`--check`). The outputs are committed
(about 150 kB). After changing an SVG:

```sh
tools/dev/run.sh python3 tools/make_icons.py          # rewrite
tools/dev/run.sh python3 tools/make_icons.py --check  # verify they are current
```

## Fonts

Inter (text; OFL-1.1) and Material Symbols Rounded (icons; Apache-2.0) are
resources of the `MetOceanViewer.Design` QML module, compiled into the
binary, so every package carries them without an install rule
(`docs/gui-design.md` §7). `mov::ui::register_fonts()` registers them at
startup, and `--self-test` fails unless every file loaded and both families
registered (`ok   fonts: Inter, …, Material Symbols Rounded`). The files are
named once, `MOV_BUNDLED_FONTS` in `src/ui/CMakeLists.txt`: the module's
resources and the list `register_fonts()` loads (`app_identity.hpp`). Inter's three weights are
the release's static TTFs, unmodified (about 1.25 MB). The icon font is a
subset of the 15 MB upstream variable font to the icons `icons.txt` names
(about 65 kB for 23 icons), keeping its four axes:

```sh
tools/dev/run.sh python3 tools/subset_icons.py          # after editing icons.txt or SOURCES.txt
tools/dev/run.sh python3 tools/subset_icons.py --check  # verify (the icon-font hook)
```

The script downloads the pinned upstream files once into a cache
(`$MOV_FONT_CACHE`, else `$XDG_CACHE_HOME/metoceanviewer/upstream-fonts`,
else `~/.cache/metoceanviewer/upstream-fonts`; in the dev image `~` is
`~/.cache/metoceanviewer-dev/home` on the host) and verifies their SHA-256.
CI's pre-commit job sets `MOV_FONT_CACHE` and caches that directory. The
script refuses a fontTools other than its `FONTTOOLS`, because the subset's
bytes depend on it. `tools/test_subset_icons.py` (hook
`icon-font-self-test`) checks that `--check` catches a stale subset, that
every other failure exits 2 (offline too), and that the three fontTools pins
agree. `--verify-upstream`, run by `package.yml` when it is started by hand, downloads Inter's
release archive and checks it and the files taken from it against
`SOURCES.txt`.

## The first start

The packages are not signed (plan §6.165), so macOS and Windows warn. What users need to
know is in `packaging/first-start.md`: the `release` job puts it at the head of the draft's
notes, and the README has the same text (`tools/test_release.py` compares them). Each
paragraph is one line, because GitHub shows a line break in release notes as one. A
release published by hand before its files came keeps the notes its author wrote.

## Known gaps

- The smoke test runs `metocean-data` offline only, so no package test
  makes the tool load a Qt plugin (TLS) itself. On Linux and Windows it
  shares the application's `qt.conf`, which the self-test covers; on macOS
  its `qt.conf` lookup is unverified. On Linux and macOS the `convert` check
  would also pass on PROJ's built-in copy (the ctest pair covers the lookup).
  A tool-side diagnostic (TLS backend, `proj.db` in use) would close both;
  it changes the CLI's interface, so it waits for the owner.
- macOS and Windows: everything is unverified until the first workflow run
  (above), including `metocean-data` in the bundle (macdeployqt with
  `-executable`, its signature, its `qt.conf` lookup) and in the Windows
  tree (windeployqt with a second binary, the installer and uninstaller).
  Of the Windows installer, its script was compiled with Inno Setup 6.7.4
  under Wine around `metocean-data` as the `dev-msvc-xwin` preset builds it
  (also under the application's name), and that installer passed
  `packaging/smoke-test.sh` there but for the programs' own checks
  (2026-12-30): it kept off a running `metocean-data`, and so did the
  uninstaller. That they keep off the running application follows only from
  the mutex's name in its executable. Windows itself has not seen it: that it shows no UAC prompt,
  and the self-tests from the installed tree, the first beta has to show. Try
  it once from an account that is not an administrator.
  The MapLibre.Location QML module (G7a) is in that set: the first
  package-macos run must check `codesign --verify --deep --strict` on the
  bundle and `otool -L` and `otool -l` (load commands, `LC_RPATH`) on its
  plugin dylib, and the first Windows run that the installed tree has
  `qml/MapLibre/Location/` with the plugin DLL. Only the AppImage has been
  built with it.
- Fonts on macOS and Windows: Inter's Medium and SemiBold files name
  themselves `Inter Medium` and `Inter SemiBold` (name ID 1) with `Inter` as
  the typographic family (name ID 16). On Linux (fontconfig) `Inter` at
  weights 500 and 600 matches them; on CoreText and DirectWrite it is
  unverified until the `qt` tests run there (`tests/ui/test_fonts.cpp`,
  "Inter matches weights 400, 500 and 600").
- The DMG background is a single 1x image; a Retina copy needs a
  multi-resolution TIFF (`tiffutil -cathidpicheck`).
- The Inno Setup uninstaller is unsigned.
