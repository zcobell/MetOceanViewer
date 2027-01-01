// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/session_words.hpp"

#include <QLocale>
#include <QString>
#include <QStringList>
#include <QtCore/QtTypes>
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <iterator>
#include <optional>
#include <ranges>
#include <span>
#include <utility>
#include <variant>

#include "mov/app/message.hpp"
#include "mov/app/plain_line.hpp"
#include "mov/app/read_error.hpp"
#include "mov/app/to_list.hpp"
#include "mov/app/to_message.hpp"
#include "mov/app/to_qstring.hpp"
#include "mov/app/write_error.hpp"
#include "mov/fetch/describe.hpp"
#include "mov/io/error.hpp"
#include "mov/io/session.hpp"
#include "mov/io/warning.hpp"

namespace mov::app::session_words {

namespace {

[[nodiscard]] QString name_of(const std::filesystem::path& file) {
  return to_qstring(fetch::printable_path(file.filename()));
}

[[nodiscard]] QString size_text(std::uint64_t bytes) {
  return QLocale{}.formattedDataSize(static_cast<qint64>(bytes));
}

}  // namespace

QString lost(std::span<const io::Warning> warnings) {
  QStringList lines;
  const auto kept = warnings.first(std::min(warnings.size(), most_lines));
  lines.reserve(static_cast<qsizetype>(kept.size()) + 1);
  std::ranges::transform(kept, std::back_inserter(lines),
                         [](const io::Warning& warning) {
                           return to_qstring(fetch::describe(warning));
                         });
  if (const std::size_t more = warnings.size() - kept.size(); more > 0) {
    lines << QStringLiteral("And %1 more.")
                 .arg(QLocale{}.toString(static_cast<qulonglong>(more)));
  }
  return lines.join(u'\n');
}

Message opening(const std::filesystem::path& file) {
  return {.title = QStringLiteral("Opening %1…").arg(name_of(file)),
          .body = {},
          .details = {}};
}

Message opened(const std::filesystem::path& file) {
  return {.title = QStringLiteral("Opened %1").arg(name_of(file)),
          .body = {},
          .details = {}};
}

Message opened_in_part(const std::filesystem::path& file, const QString& lost) {
  return {.title =
              QStringLiteral("Opened %1, but not all of it").arg(name_of(file)),
          .body = QStringLiteral(
              "This version cannot show everything in the file. The file "
              "stays as it is: save this session under another name."),
          .details = lost};
}

Message not_opened(const std::filesystem::path& file, const ReadError& why) {
  Message message = to_message(why);
  message.title = QStringLiteral("%1 could not be opened").arg(name_of(file));
  return message;
}

Message saving(const std::filesystem::path& file) {
  return {.title = QStringLiteral("Saving %1…").arg(name_of(file)),
          .body = {},
          .details = {}};
}

Message saved(const std::filesystem::path& file, const SavedFile& how) {
  QStringList body;
  if (how.bytes) {
    body << QStringLiteral("The file has %1.").arg(size_text(*how.bytes));
  }
  if (not how.durable) {
    body << QStringLiteral(
        "The system could not confirm that it reached the disk.");
  }
  if (not how.left_out.isEmpty()) {
    body << QStringLiteral(
        "It has no room for some data of the networks. They are asked for "
        "again when the session is opened.");
  }
  return {.title = QStringLiteral("Saved %1").arg(name_of(file)),
          .body = body.join(u' '),
          .details = how.left_out.join(u'\n')};
}

QStringList names_of(std::span<const io::SessionAnswer> answers) {
  QStringList names = to_list(
      answers | std::views::transform([](const io::SessionAnswer& answer) {
        return plain_line(answer.name.view());
      }));
  names.removeDuplicates();
  return names;
}

Message not_saved(const std::filesystem::path& file, const WriteError& why) {
  Message message = to_message(why);
  message.title = QStringLiteral("%1 was not saved").arg(name_of(file));
  return message;
}

Message wait_for_save() {
  return {.title = QStringLiteral("A session is being saved"),
          .body = QStringLiteral("Try again when it is done."),
          .details = {}};
}

Message wait_for_open() {
  return {.title = QStringLiteral("A session is being opened"),
          .body = QStringLiteral("Try again when it is done."),
          .details = {}};
}

Message ask_open(const std::filesystem::path& file, bool changed,
                 std::size_t files) {
  QStringList body;
  if (changed) {
    body << QStringLiteral(
        "This session has changes that are not saved. They would be lost.");
  }
  if (files == 1) {
    body << QStringLiteral(
        "A file is still being added to it. It would not be.");
  } else if (files > 1) {
    body << QStringLiteral(
                "%1 files are still being added to it. They would not be.")
                .arg(QLocale{}.toString(static_cast<qulonglong>(files)));
  }
  return {.title =
              changed
                  ? QStringLiteral("Open %1 without saving?").arg(name_of(file))
                  : QStringLiteral("Open %1 now?").arg(name_of(file)),
          .body = body.join(u' '),
          .details = {}};
}

Message ask_replace(const std::filesystem::path& file) {
  return {
      .title =
          QStringLiteral("Another program has changed %1").arg(name_of(file)),
      .body = QStringLiteral("The session is not saved. To replace the "
                             "file loses what the other one wrote."),
      .details = {}};
}

Message no_session_holds(const QString& name, const io::FormatError& why) {
  return {.title = QStringLiteral("%1 cannot be saved in a session").arg(name),
          .body = QStringLiteral("Remove it before you save this session."),
          .details = to_qstring(fetch::describe(io::Error{why}))};
}

Message too_large() {
  return {.title = QStringLiteral("This session is too large to be saved"),
          .body = QStringLiteral(
              "Its layers are too large together. Remove some of them before "
              "you save it."),
          .details = {}};
}

}  // namespace mov::app::session_words
