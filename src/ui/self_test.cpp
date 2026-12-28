// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/ui/self_test.hpp"

#include <QBuffer>
#include <QByteArray>
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QGeoServiceProvider>
#include <QGuiApplication>
#include <QIODevice>
#include <QIcon>
#include <QImage>
#include <QImageReader>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QSqlDatabase>
#include <QSslSocket>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <QUtf8StringView>
#include <QVariantMap>
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <expected>
#include <filesystem>
#include <functional>
#include <iostream>
#include <optional>
#include <ostream>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

#include "mov/core/geo.hpp"
#include "mov/io/netcdf_library.hpp"
#include "mov/io/projection.hpp"
#include "mov/ui/app_identity.hpp"
#include "mov/ui/fonts.hpp"
#include "mov/ui/startup.hpp"

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace mov::ui {

namespace {

// A check's outcome: a detail to print on success, the reason on failure.
using Outcome = std::expected<std::string, std::string>;

// The maplibre plugin file Qt's plugin search would find, for the report.
[[nodiscard]] std::optional<QString> maplibre_plugin_file() {
  for (const QString& dir : QCoreApplication::libraryPaths()) {
    const QFileInfoList found =
        QDir(dir + QStringLiteral("/geoservices"))
            .entryInfoList({QStringLiteral("*maplibre*")}, QDir::Files);
    if (not found.isEmpty()) {
      return found.constFirst().absoluteFilePath();
    }
  }
  return std::nullopt;
}

[[nodiscard]] Outcome check_maplibre_plugin() {
  const QGeoServiceProvider provider(QStringLiteral("maplibre"));
  if (provider.error() != QGeoServiceProvider::NoError) {
    return std::unexpected{provider.errorString().toStdString() +
                           " (available: " +
                           QGeoServiceProvider::availableServiceProviders()
                               .join(QStringLiteral(", "))
                               .toStdString() +
                           "; plugin search path: " +
                           QCoreApplication::libraryPaths()
                               .join(QStringLiteral(", "))
                               .toStdString() +
                           ")"};
  }
  if (provider.mappingManager() == nullptr or
      provider.mappingError() != QGeoServiceProvider::NoError) {
    return std::unexpected{"no mapping engine: " +
                           provider.mappingErrorString().toStdString()};
  }
  return "loaded from " +
         maplibre_plugin_file().value_or(QStringLiteral("?")).toStdString();
}

// Compiles the main window without creating it: resolves every import of
// the module's QML, but needs neither a window nor GL.
[[nodiscard]] Outcome check_main_qml() {
  QQmlEngine engine;
  QQmlComponent component(&engine);
  component.loadFromModule(QUtf8StringView{app_identity::qml_module},
                           QUtf8StringView{app_identity::main_window_type});
  if (not component.isReady()) {
    return std::unexpected{component.errorString().trimmed().toStdString()};
  }
  return "compiled";
}

// Add data's file chooser (Main.qml) is the platform's where there is one,
// and Qt Quick's own otherwise (an AppImage without a platform theme):
// that fallback is a module of its own, QtQuick.Dialogs.quickimpl, which
// only a dialog shown at run time loads. Compiled here, so a package
// without it (or without what it imports) fails.
[[nodiscard]] Outcome check_file_dialog_fallback() {
  QQmlEngine engine;
  QQmlComponent component(&engine);
  component.setData(
      "import QtQuick.Dialogs.quickimpl as Fallback\nFallback.FileDialog {}\n",
      QUrl{});
  if (not component.isReady()) {
    return std::unexpected{component.errorString().trimmed().toStdString()};
  }
  return "QtQuick.Dialogs.quickimpl";
}

[[nodiscard]] Outcome check_window_icon() {
  constexpr int size = 64;
  if (QGuiApplication::windowIcon().pixmap(size).isNull()) {
    return std::unexpected{std::string{"empty (no SVG image plugin?)"}};
  }
  return "renders";
}

// Mapbox's satellite tiles are JPEG, which MapLibre decodes with Qt's image
// format plugins: written and read back, so that the plugin itself is asked.
[[nodiscard]] Outcome check_jpeg() {
  QImage drawn{16, 16, QImage::Format_RGB32};
  drawn.fill(Qt::gray);
  QByteArray bytes;
  QBuffer buffer{&bytes};
  if (not buffer.open(QIODevice::WriteOnly) or not drawn.save(&buffer, "JPG") or
      QImage::fromData(bytes).size() != drawn.size()) {
    return std::unexpected{
        "no JPEG image plugin (formats: " +
        QImageReader::supportedImageFormats().join(", ").toStdString() + ")"};
  }
  return "decodes";
}

// The basemap and its tiles are HTTPS.
[[nodiscard]] Outcome check_tls() {
  if (not QSslSocket::supportsSsl()) {
    return std::unexpected{"no TLS backend (available: " +
                           QSslSocket::availableBackends()
                               .join(QStringLiteral(", "))
                               .toStdString() +
                           ")"};
  }
  return "backend " + QSslSocket::activeBackend().toStdString();
}

// MapLibre's tile cache is an SQLite database through Qt Sql.
[[nodiscard]] Outcome check_sqlite() {
  if (not QSqlDatabase::isDriverAvailable(QStringLiteral("QSQLITE"))) {
    return std::unexpected{
        "no QSQLITE driver (available: " +
        QSqlDatabase::drivers().join(QStringLiteral(", ")).toStdString() + ")"};
  }
  return "QSQLITE";
}

#if defined(_WIN32)
// netCDF-C reads paths in the active code page; the manifest makes it UTF-8.
[[nodiscard]] Outcome check_code_page() {
  const UINT code_page = GetACP();
  if (code_page != CP_UTF8) {
    return std::unexpected{"active code page " + std::to_string(code_page) +
                           ", not UTF-8 (is the manifest embedded?)"};
  }
  return "UTF-8";
}
#endif

[[nodiscard]] std::string reason(io::ProjectionErrc code) {
  switch (code) {
    case io::ProjectionErrc::unknown_crs:
      return "EPSG:26915 is not in the database";
    case io::ProjectionErrc::transform_failed:
      return "no transformation from EPSG:26915 to WGS84";
    case io::ProjectionErrc::database_unavailable:
      return "the database is unavailable";
  }
  std::unreachable();
}

// The database PROJ opens must be the one shipped beside the executable (or
// the one MOV_PROJ_DATA names): any other copy, such as one built in, would
// hide a package that lacks its database.
[[nodiscard]] Outcome check_projection_database() {
  const QString override_dir = qEnvironmentVariable("MOV_PROJ_DATA");
  const std::filesystem::path expected_dir =
      override_dir.isEmpty()
          ? packaged_projection_data_dir()
          : std::filesystem::path{override_dir.toStdU16String()};
  const std::string source =
      override_dir.isEmpty() ? std::string{} : " (from MOV_PROJ_DATA)";
  const std::optional<std::filesystem::path> used =
      io::projection_database_path();
  if (not used) {
    return std::unexpected{"no usable proj.db; looked in " +
                           expected_dir.string() + source};
  }
  std::error_code error;
  if (not std::filesystem::equivalent(used->parent_path(), expected_dir,
                                      error)) {
    return std::unexpected{used->string() + " is not the one in " +
                           expected_dir.string() + source};
  }
  constexpr auto utm_15n_nad83 = core::Epsg::make(26915);
  static_assert(utm_15n_nad83.has_value());
  if (const auto projector = io::Projector::make(*utm_15n_nad83);
      not projector) {
    return std::unexpected{used->string() + ": " +
                           reason(projector.error().code)};
  }
  return used->string() + source;
}

// "4.9.3 of Oct  7 2026 ..." -> "4.9.3".
[[nodiscard]] Outcome check_netcdf() {
  const std::string_view text = io::netcdf_library_version();
  const std::string_view version = text.substr(0, text.find(' '));
  if (version.empty()) {
    return std::unexpected{std::string{"no version"}};
  }
  return std::string{version};
}

bool report(std::ostream& out, std::string_view name, const Outcome& outcome) {
  out << (outcome ? "ok   " : "FAIL ") << name << ": "
      << (outcome ? *outcome : outcome.error()) << '\n';
  return outcome.has_value();
}

}  // namespace

SelfTestMode self_test_mode(const QStringList& arguments) {
  if (arguments.contains(QStringLiteral("--self-test=render"))) {
    return SelfTestMode::render;
  }
  if (arguments.contains(QStringLiteral("--self-test=keychain"))) {
    return SelfTestMode::keychain;
  }
  if (arguments.contains(QStringLiteral("--self-test"))) {
    return SelfTestMode::basic;
  }
  return SelfTestMode::none;
}

void attach_parent_console() {
#if defined(_WIN32)
  // Only when nothing was redirected: a redirection's handles are inherited
  // and must stay.
  const HANDLE handle = GetStdHandle(STD_OUTPUT_HANDLE);
  if ((handle == nullptr or handle == INVALID_HANDLE_VALUE) and
      AttachConsole(ATTACH_PARENT_PROCESS) != 0) {
    FILE* stream = nullptr;
    static_cast<void>(freopen_s(&stream, "CONOUT$", "w", stdout));
    static_cast<void>(freopen_s(&stream, "CONOUT$", "w", stderr));
    std::cout.clear();
    std::cerr.clear();
  }
#endif
}

std::expected<std::string, std::string> check_fonts(
    const FontRegistration& fonts) {
  if (not fonts.failed.isEmpty()) {
    return std::unexpected{
        "cannot load " + fonts.failed.join(QStringLiteral(", ")).toStdString()};
  }
  QStringList missing;
  for (const std::string_view family : {body_font_family, icon_font_family}) {
    const QString name = QUtf8StringView{family}.toString();
    if (not fonts.families.contains(name)) {
      missing.append(name);
    }
  }
  if (not missing.isEmpty()) {
    return std::unexpected{
        "not registered: " + missing.join(QStringLiteral(", ")).toStdString() +
        " (registered: " +
        (fonts.families.isEmpty()
             ? std::string{"none"}
             : fonts.families.join(QStringLiteral(", ")).toStdString()) +
        ")"};
  }
  return fonts.families.join(QStringLiteral(", ")).toStdString();
}

bool run_self_test(std::ostream& out, const FontRegistration& fonts) {
  // Every check runs (in order: a braced list is evaluated left to right),
  // so one run reports every missing piece.
  const std::array results{
      report(out, "maplibre geoservices plugin", check_maplibre_plugin()),
      report(out, "QML module", check_main_qml()),
      report(out, "file dialog fallback", check_file_dialog_fallback()),
      report(out, "window icon", check_window_icon()),
      report(out, "satellite tile format", check_jpeg()),
      report(out, "fonts", check_fonts(fonts)),
      report(out, "TLS", check_tls()),
      report(out, "SQL driver", check_sqlite()),
#if defined(_WIN32)
      report(out, "code page", check_code_page()),
#endif
      report(out, "PROJ database", check_projection_database()),
      report(out, "netCDF-C", check_netcdf()),
  };
  const bool passed = std::ranges::all_of(results, std::identity{});
  out << (passed ? "self-test passed\n" : "self-test FAILED\n") << std::flush;
  return passed;
}

}  // namespace mov::ui
