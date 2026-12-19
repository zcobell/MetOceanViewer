// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/settings_file.hpp"

#include <QFileInfo>
#include <QMetaType>
#include <QSettings>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <expected>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "mov/view/settings.hpp"

namespace mov::app {

namespace {

[[nodiscard]] QString to_qstring(const std::filesystem::path& file) {
  return QFileInfo{file}.filePath();
}

[[nodiscard]] std::optional<SettingsFileFault> fault_of(
    QSettings::Status status) noexcept {
  switch (status) {
    case QSettings::NoError:
      return std::nullopt;
    case QSettings::AccessError:
      return SettingsFileFault::access;
    case QSettings::FormatError:
      return SettingsFileFault::format;
  }
  return SettingsFileFault::format;  // not an enumerator
}

/// A value as text. QSettings reads an unquoted value with commas in it
/// as a list; its items are joined back as they were.
[[nodiscard]] std::string text_of(const QVariant& value) {
  if (value.typeId() == QMetaType::QStringList) {
    return value.toStringList().join(u',').toStdString();
  }
  return value.toString().toStdString();
}

}  // namespace

SettingsRead read_settings_file(const std::filesystem::path& file) {
  const QSettings settings{to_qstring(file), QSettings::IniFormat};
  view::SettingsEntries entries;
  for (const QString& key : settings.allKeys()) {
    entries.insert_or_assign(key.toStdString(), text_of(settings.value(key)));
  }
  std::optional<SettingsReadError> error;
  if (const auto fault = fault_of(settings.status())) {
    error = SettingsReadError{.fault = *fault, .file = file};
  }
  view::ParsedSettings parsed = view::parse_user_settings(entries);
  return SettingsRead{
      .settings = parsed.settings,
      .report = SettingsReport{.error = std::move(error),
                               .rejected = std::move(parsed.problems)}};
}

std::expected<void, SettingsWriteError> write_settings_file(
    const std::filesystem::path& file, const view::SettingsEntries& entries) {
  QSettings settings{to_qstring(file), QSettings::IniFormat};
  for (const std::string_view key : view::retired_setting_keys) {
    settings.remove(
        QString::fromUtf8(key.data(), static_cast<qsizetype>(key.size())));
  }
  for (const auto& [key, value] : entries) {
    settings.setValue(QString::fromStdString(key),
                      QString::fromStdString(value));
  }
  settings.sync();
  if (const auto fault = fault_of(settings.status())) {
    return std::unexpected{SettingsWriteError{.cause = *fault, .file = file}};
  }
  return {};
}

}  // namespace mov::app
