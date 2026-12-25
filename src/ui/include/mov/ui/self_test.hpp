// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <QStringList>
#include <cstdint>
#include <expected>
#include <iosfwd>
#include <string>

/// The packaging smoke test (docs/packaging.md): `metoceanviewer --self-test`
/// checks that a packaged application finds what it loads at run time.
namespace mov::ui {

class CompositionRoot;
struct FontRegistration;

enum class SelfTestMode : std::uint8_t {
  none,      // no self-test: start the application
  basic,     // --self-test: no window, no GL, no network
  render,    // --self-test=render: basic, then a map and a chart's line
  keychain,  // --self-test=keychain: basic, then the platform keychain
};

/// The self-test the command line asks for.
[[nodiscard]] SelfTestMode self_test_mode(const QStringList& arguments);

/// Windows: a GUI-subsystem program has no console, so when its standard
/// output is not redirected the self-test writes to the console of the
/// shell that started it. Elsewhere it does nothing.
void attach_parent_console();

/// The checks of --self-test, one line each to `out`:
///   - Qt Location loads the "maplibre" geoservices plugin (its path) and
///     its mapping engine;
///   - the main window's QML compiles (every QML import is deployed);
///   - the window icon renders (the SVG image plugin is deployed);
///   - the bundled fonts registered (check_fonts on `fonts`, what
///     register_fonts() returned);
///   - Qt's TLS backend works (HTTPS tiles) and Qt Sql has SQLite (MapLibre's
///     tile cache);
///   - Windows: the active code page is UTF-8 (the manifest is embedded);
///   - PROJ opens the packaged proj.db (or the one MOV_PROJ_DATA names),
///     not some other copy, and converts EPSG:26915;
///   - the netCDF-C version.
/// No window, GL or network. Call it after the startup steps of startup.hpp
/// (prepare_process) and register_fonts() (mov/ui/fonts.hpp).
/// Returns true when every check passed.
[[nodiscard]] bool run_self_test(std::ostream& out,
                                 const FontRegistration& fonts);

/// The font check of --self-test: every bundled font file loaded, and the
/// registered families include body_font_family and icon_font_family
/// (mov/ui/fonts.hpp). Returns the families, or what failed.
[[nodiscard]] std::expected<std::string, std::string> check_fonts(
    const FontRegistration& fonts);

/// --self-test=render: loads the root's main window with a local
/// background-only style and, in a window of its own, a chart's line drawn by
/// the application's LineLayer (Qt Quick Shapes). From the event loop, waits
/// (at most 30 s) until the map area shows the style's color and the other
/// window a line, then reports to `out` and ends the event loop with exit code
/// 0 or 1. Needs a display and GL. Returns false if a window did not load
/// (reported already).
[[nodiscard]] bool start_render_self_test(CompositionRoot& root,
                                          std::ostream& out);

/// --self-test=keychain: from the event loop, writes a test key to the
/// platform keychain under the service
/// "io.github.zcobell.metoceanviewer.tests" (never the application's
/// entries), reads it back and removes it, through SecretStore. Reports
/// each step to `out` and ends the event loop with exit code 0 when all
/// three answered within 20 s from the keychain itself, 1 otherwise (the
/// plain-text fallback is a failure: QtKeychain found no backend, e.g.
/// libsecret did not load). `context` owns the steps. Needs a keychain that
/// answers without a prompt (packaging/smoke-test.sh runs it on a private
/// Secret Service, tests/app/with_private_keyring.sh).
void start_keychain_self_test(QObject& context, std::ostream& out);

}  // namespace mov::ui
