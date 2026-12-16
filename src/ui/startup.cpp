// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/ui/startup.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QGuiApplication>
#include <QIcon>
#include <QMapLibre/Utils>
#include <QQuickWindow>
#include <QSGRendererInterface>
#include <QString>
#include <QUtf8StringView>
#include <filesystem>
#include <utility>

#include "mov/core/version.hpp"
#include "mov/io/projection.hpp"
#include "mov/ui/app_identity.hpp"

namespace mov::ui {

namespace {

QSGRendererInterface::GraphicsApi to_graphics_api(
    const QMapLibre::RendererType renderer) {
  switch (renderer) {
    case QMapLibre::OpenGL:
      return QSGRendererInterface::OpenGL;
    case QMapLibre::Vulkan:
      return QSGRendererInterface::Vulkan;
    case QMapLibre::Metal:
      return QSGRendererInterface::Metal;
  }
  std::unreachable();
}

}  // namespace

void select_graphics_api() {
  // MapLibre draws into a texture of the API it was built for; Qt Quick must
  // use the same one (its default on Windows is Direct3D).
  QQuickWindow::setGraphicsApi(
      to_graphics_api(QMapLibre::supportedRendererType()));
}

void set_application_metadata() {
  QGuiApplication::setApplicationName(
      QUtf8StringView{app_identity::name}.toString());
  QGuiApplication::setApplicationDisplayName(
      QUtf8StringView{app_identity::name}.toString());
  QGuiApplication::setApplicationVersion(QString::fromUtf8(core::version()));
  // The organization name and domain namespace QSettings; the desktop file
  // name is the Linux .desktop entry's basename (the application id).
  QGuiApplication::setOrganizationName(
      QUtf8StringView{app_identity::name}.toString());
  QGuiApplication::setOrganizationDomain(QStringLiteral("zcobell.github.io"));
  QGuiApplication::setDesktopFileName(
      QUtf8StringView{app_identity::id}.toString());
  // qt_add_qml_module puts RESOURCES under /qt/qml/<URI path>/ (the default
  // resource prefix of qt_standard_project_setup(REQUIRES 6.5+)), keeping
  // their path relative to src/ui/qml.
  QGuiApplication::setWindowIcon(
      QIcon(QStringLiteral(":/qt/qml/") +
            QUtf8StringView{app_identity::qml_module}.toString() +
            QStringLiteral("/images/app-icon.svg")));
}

std::filesystem::path packaged_projection_data_dir() {
  const QDir dir(QCoreApplication::applicationDirPath() + u'/' +
                 QUtf8StringView{app_identity::proj_data_dir}.toString());
  return dir.filesystemAbsolutePath();
}

void prepare_process() {
  set_application_metadata();
  // Without a staged proj.db, PROJ's defaults; the self-test's PROJ check
  // catches a package that lacks it.
  static_cast<void>(
      io::use_projection_data_dir_if_present(packaged_projection_data_dir()));
}

}  // namespace mov::ui
