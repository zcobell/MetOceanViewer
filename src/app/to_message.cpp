// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/to_message.hpp"

#include <QString>
#include <QStringList>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <variant>

#include "mov/app/to_list.hpp"
#include "mov/app/to_qstring.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/provider/capabilities.hpp"
#include "mov/core/provider/gauge.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/fetch/describe.hpp"
#include "mov/fetch/thrown.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/view/settings.hpp"

namespace mov::app {

namespace {

/// describe()'s phrase as a sentence: a capital first letter and a full
/// stop.
[[nodiscard]] QString sentence(std::string_view phrase) {
  QString out = to_qstring(phrase);
  if (out.isEmpty()) {
    return out;
  }
  out[0] = out[0].toUpper();
  if (not out.endsWith(u'.') and not out.endsWith(u'?') and
      not out.endsWith(u'!')) {
    out += u'.';
  }
  return out;
}

[[nodiscard]] QString day(core::Time t) {
  return to_qstring(
      std::format("{:%F}", std::chrono::floor<std::chrono::days>(t)));
}

}  // namespace

QString thrown_sentence(fetch::Thrown thrown) {
  switch (thrown) {
    case fetch::Thrown::out_of_memory:
      return QStringLiteral("There was not enough memory.");
    case fetch::Thrown::other:
      break;
  }
  return QStringLiteral("An internal error stopped it.");
}

namespace {

/// What the app was doing with the settings file.
enum class FileUse : std::uint8_t { read, write };

[[nodiscard]] std::string_view verb(FileUse use) noexcept {
  switch (use) {
    case FileUse::read:
      return "read";
    case FileUse::write:
      break;
  }
  return "write";
}

/// Why the settings file could not be read or written.
[[nodiscard]] QString file_fault_body(SettingsFileFault fault,
                                      const std::filesystem::path& file,
                                      FileUse use) {
  const std::string path = fetch::printable_path(file);
  switch (fault) {
    case SettingsFileFault::access:
      return to_qstring(
          std::format("MetOceanViewer cannot {} {}.", verb(use), path));
    case SettingsFileFault::format:
      break;
  }
  return to_qstring(
      std::format("The file {} is not a settings file MetOceanViewer can {}.",
                  path, verb(use)));
}

/// The title of every message about a file the app could not read.
[[nodiscard]] QString file_not_read() {
  return QStringLiteral("The file could not be read");
}

[[nodiscard]] QString refused_body(const io::RefreshRefused& refused) {
  return std::visit(
      core::Overloaded{
          [](const io::NotNewer& n) {
            return QStringLiteral(
                       "The list the server sent (made %1) is not newer "
                       "than the one in use (made %2).")
                .arg(day(n.refreshed), day(n.current));
          },
          [](const io::TooFewStations& n) {
            return QStringLiteral(
                       "The list the server sent has %1 stations, fewer "
                       "than half of the %2 in the list in use.")
                .arg(static_cast<qulonglong>(n.refreshed))
                .arg(static_cast<qulonglong>(n.current));
          }},
      refused);
}

[[nodiscard]] QString coops_not_offered(core::coops::NotOffered why) {
  using enum core::coops::NotOffered;
  switch (why) {
    case product:
      return QStringLiteral("The station does not measure this product.");
    case interval:
      return QStringLiteral(
          "The station does not offer this product at this interval.");
    case predictions:
      return QStringLiteral("The station has no tide predictions.");
    case datum:
      break;
  }
  return QStringLiteral("The station does not serve this datum.");
}

[[nodiscard]] QString usgs_not_offered(core::usgs::NotOffered why) {
  using enum core::usgs::NotOffered;
  switch (why) {
    case parameter:
      return QStringLiteral("The site does not measure this parameter.");
    case statistic:
      return QStringLiteral(
          "The site does not offer this parameter with this statistic.");
    case series:
      break;
  }
  return QStringLiteral("The site has no such series.");
}

[[nodiscard]] QString problem_line(const view::SettingProblem& problem) {
  const std::string value = fetch::printable(problem.value);
  switch (problem.fault) {
    case view::ValueFault::unreadable:
      return to_qstring(std::format("{}: \"{}\" is not one of its values",
                                    fetch::printable(problem.key), value));
    case view::ValueFault::out_of_range:
      break;
  }
  return to_qstring(std::format("{}: {} is out of range",
                                fetch::printable(problem.key), value));
}

}  // namespace

Message to_message(const fetch::Failure& failure) {
  return Message{.title = QStringLiteral("The download failed"),
                 .body = sentence(fetch::describe(failure)),
                 .details = {}};
}

Message to_message(const io::Error& error) {
  return Message{.title = file_not_read(),
                 .body = sentence(fetch::describe(error)),
                 .details = {}};
}

Message to_message(const ReadError& error) {
  return std::visit(
      core::Overloaded{[](const io::Error& e) { return to_message(e); },
                       [](fetch::Thrown thrown) {
                         return Message{.title = file_not_read(),
                                        .body = thrown_sentence(thrown),
                                        .details = {}};
                       }},
      error);
}

Message to_message(const providers::RefreshProblem& problem) {
  const QString title = QStringLiteral("The station list was not updated");
  return std::visit(
      core::Overloaded{
          [&](const fetch::Failure& failure) {
            return Message{.title = title,
                           .body = sentence(fetch::describe(failure)),
                           .details = {}};
          },
          [&](const io::RefreshRefused& refused) {
            return Message{
                .title = title, .body = refused_body(refused), .details = {}};
          },
          [&](const providers::Incomplete& incomplete) {
            const QStringList units =
                to_list(incomplete.failed_units |
                        std::views::transform([](const fetch::UnitLabel& unit) {
                          return to_qstring(fetch::describe(unit));
                        }));
            return Message{
                .title = title,
                .body = QStringLiteral("%1 of its requests failed, so the "
                                       "list would be incomplete.")
                            .arg(static_cast<qulonglong>(
                                incomplete.failed_units.size())),
                .details = units.join(u'\n')};
          },
          [&](const providers::TooFewDatumTables& datums) {
            return Message{
                .title = title,
                .body = QStringLiteral(
                            "Only %1 stations came with datum tables, "
                            "fewer than half of the %2 in the list in use.")
                            .arg(static_cast<qulonglong>(datums.refreshed))
                            .arg(static_cast<qulonglong>(datums.current)),
                .details = {}};
          }},
      problem);
}

Message to_message(const core::QueryProblem& problem) {
  const QString title = QStringLiteral("This request cannot be sent");
  return Message{
      .title = title,
      .body = std::visit(
          core::Overloaded{
              [](const core::RangeOutOfBounds&) {
                return QStringLiteral(
                    "The time range is outside the dates the app can "
                    "handle.");
              },
              [](core::coops::NotOffered why) {
                return coops_not_offered(why);
              },
              [](core::usgs::NotOffered why) { return usgs_not_offered(why); },
              [](const core::gauge::NotOffered&) {
                return QStringLiteral(
                    "This station does not offer that series.");
              }},
          problem),
      .details = {}};
}

Message to_message(const SettingsReadError& error) {
  return Message{
      .title = QStringLiteral("Your settings could not be read"),
      .body = file_fault_body(error.fault, error.file, FileUse::read) +
              QStringLiteral(" The defaults are used."),
      .details = {}};
}

Message to_message(const SettingsWriteError& error) {
  return Message{
      .title = QStringLiteral("Your settings could not be saved"),
      .body = std::visit(
          core::Overloaded{
              [&](SettingsFileFault fault) {
                return file_fault_body(fault, error.file, FileUse::write);
              },
              [](fetch::Thrown thrown) { return thrown_sentence(thrown); }},
          error.cause),
      .details = {}};
}

std::optional<Message> to_message(
    std::span<const view::SettingProblem> problems) {
  if (problems.empty()) {
    return std::nullopt;
  }
  const QStringList lines =
      to_list(problems | std::views::transform(problem_line));
  return Message{
      .title = QStringLiteral("Some settings were reset"),
      .body = lines.size() == 1
                  ? QStringLiteral(
                        "A stored setting had a value this version does not "
                        "take, so its default is used.")
                  : QStringLiteral(
                        "%1 stored settings had values this version does not "
                        "take, so their defaults are used.")
                        .arg(lines.size()),
      .details = lines.join(u'\n')};
}

}  // namespace mov::app
