// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/session_commands.hpp"

#include <QObject>
#include <QStandardPaths>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <filesystem>
#include <optional>
#include <utility>
#include <variant>

#include "mov/app/message.hpp"
#include "mov/app/notification_list_model.hpp"
#include "mov/app/recent_sessions.hpp"
#include "mov/app/session_words.hpp"
#include "mov/app/sessions.hpp"
#include "mov/app/to_qstring.hpp"
#include "mov/app/toast.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/io/file_type.hpp"
#include "mov/view/add_data.hpp"

namespace mov::app {

namespace {

/// Of a local URL.
[[nodiscard]] std::filesystem::path local_path(const QUrl& file) {
  return std::filesystem::path{file.toLocalFile().toStdU16String()};
}

[[nodiscard]] Toast error_toast(Message message) {
  return {.kind = Toast::Kind::error,
          .message = std::move(message),
          .origin = std::nullopt};
}

}  // namespace

SessionCommands::SessionCommands(Sessions& sessions,
                                 const RecentSessions& recent,
                                 NotificationListModel& toasts, QObject* parent)
    : QObject{parent}, sessions_{sessions}, recent_{recent}, toasts_{toasts} {
  QObject::connect(&sessions, &Sessions::fileChanged, this,
                   &SessionCommands::titleChanged);
  QObject::connect(&sessions, &Sessions::changedChanged, this,
                   &SessionCommands::titleChanged);
  QObject::connect(&sessions, &Sessions::openHeld, this,
                   &SessionCommands::open);
  QObject::connect(&sessions, &Sessions::saveEnded, this,
                   &SessionCommands::on_save_ended);
}

SessionCommands::~SessionCommands() = default;

// ---- What the window says ----

QString SessionCommands::title() const {
  const bool changed = sessions_.changed();
  if (not sessions_.has_file() and not changed) {
    return {};
  }
  const QString name =
      sessions_.has_file() ? fileName() : QStringLiteral("Untitled");
  return changed ? name + u'*' : name;
}

QString SessionCommands::fileName() const {
  return path_of(sessions_.file())
      .transform(session_words::name_of)
      .value_or(QString{});
}

bool SessionCommands::needsFile() const noexcept {
  return not std::holds_alternative<SavedIn>(sessions_.file());
}

SessionCommands::Next SessionCommands::next() const noexcept {
  if (not next_) {
    return Next::Nothing;
  }
  return std::visit(
      core::Overloaded{[](const StartNewNext&) { return Next::StartNew; },
                       [](const OpenNext&) { return Next::Open; },
                       [](const QuitNext&) { return Next::Quit; }},
      *next_);
}

QString SessionCommands::nextFileName() const {
  const auto* const open = next_ ? std::get_if<OpenNext>(&*next_) : nullptr;
  return open != nullptr ? session_words::name_of(open->file) : QString{};
}

QStringList SessionCommands::nameFilters() {
  const view::FileKindInfo& kind = view::file_kind(io::FileType::session);
  return {QStringLiteral("%1 (%2)").arg(to_qstring(kind.label),
                                        to_qstring(kind.patterns)),
          QStringLiteral("All files (*)")};
}

// ---- What comes next ----

void SessionCommands::startNew() { request(StartNewNext{}); }

void SessionCommands::open(std::filesystem::path file) {
  request(OpenNext{.file = std::move(file)});
}

void SessionCommands::openFile(const QUrl& file) {
  if (file.isLocalFile()) {
    open(local_path(file));
  } else {
    toasts_.post(error_toast(session_words::no_file_to_open()));
  }
}

void SessionCommands::openRecent(int row) {
  if (auto file = recent_.file(row)) {
    open(*std::move(file));
  }
}

bool SessionCommands::may_quit() {
  if (sessions_.saving() or sessions_.would_lose()) {
    request(QuitNext{});
    return false;
  }
  return true;
}

void SessionCommands::request(NextStep next) {
  next_ = std::move(next);
  go_on();
}

void SessionCommands::go_on() {
  if (not next_ or sessions_.saving()) {
    return;
  }
  if (sessions_.would_lose()) {
    ask(Question::SaveFirst);
    return;
  }
  static_cast<void>(answer(question_));
  // Taken first: what is done may ask for something else.
  const NextStep next = *std::exchange(next_, std::nullopt);
  std::visit(
      core::Overloaded{
          // Neither is refused: nothing is being saved.
          [this](const StartNewNext&) {
            static_cast<void>(sessions_.start_new());
          },
          [this](const OpenNext& open) {
            static_cast<void>(sessions_.open(open.file));
          },
          [this](const QuitNext&) { Q_EMIT quitReady(); }},
      next);
}

// ---- The question ----

void SessionCommands::ask(Question question) {
  question_ = question;
  Q_EMIT questionChanged();
}

bool SessionCommands::answer(Question question) {
  if (question_ != question or question == Question::NoQuestion) {
    return false;
  }
  ask(Question::NoQuestion);
  return true;
}

void SessionCommands::saveFirst() {
  if (not answer(Question::SaveFirst)) {
    return;
  }
  if (next() == Next::Quit) {
    Q_EMIT quitAnswered();
  }
  if (sessions_.opening()) {
    sessions_.cancel();  // while one is opened none is saved
  }
  save();
}

void SessionCommands::discard() {
  if (not answer(Question::SaveFirst)) {
    return;
  }
  sessions_.agree_to_lose();
  if (next() == Next::Quit) {
    Q_EMIT quitAnswered();
  }
  go_on();
}

void SessionCommands::replace() {
  if (answer(Question::Replace)) {
    if (auto file = path_of(sessions_.file())) {
      on_save_started(sessions_.save_as(*std::move(file)));
    }
  }
}

void SessionCommands::giveUp(Question question) {
  if (answer(question)) {
    next_.reset();
  }
}

// ---- Saving ----

void SessionCommands::save() { on_save_started(sessions_.save()); }

void SessionCommands::saveAs() { Q_EMIT saveFileRequested(proposed_file()); }

void SessionCommands::saveTo(const QUrl& file) {
  if (file.isLocalFile()) {
    on_save_started(sessions_.save_as(local_path(file)));
    return;
  }
  next_.reset();
  toasts_.post(error_toast(session_words::no_file_to_save()));
}

void SessionCommands::dropFile() { next_.reset(); }

void SessionCommands::on_save_started(Sessions::SaveStart start) {
  switch (start) {
    case Sessions::SaveStart::started:
      break;  // on_save_ended
    case Sessions::SaveStart::needs_path:
      saveAs();
      break;
    case Sessions::SaveStart::refused:
      next_.reset();
      break;
  }
}

void SessionCommands::on_save_ended(Sessions::End end) {
  switch (end) {
    case Sessions::End::done:
      go_on();
      break;
    case Sessions::End::failed:
      next_.reset();
      break;
    case Sessions::End::changed_on_disk:
      ask(Question::Replace);
      break;
  }
}

QUrl SessionCommands::proposed_file() const {
  const auto here = path_of(sessions_.file());
  // Over a file that was opened in part goes nothing.
  const std::filesystem::path name =
      std::holds_alternative<OpenedInPart>(sessions_.file())
          ? here->stem().concat(" copy.movs")
          : here.value_or("Untitled.movs").filename();
  const std::filesystem::path folder =
      here.or_else([this] { return recent_.file(0); })
          .transform([](const auto& last) { return last.parent_path(); })
          .value_or(std::filesystem::path{
              QStandardPaths::writableLocation(
                  QStandardPaths::DocumentsLocation)
                  .toStdU16String()});
  return QUrl::fromLocalFile(
      QString::fromStdU16String((folder / name).u16string()));
}

}  // namespace mov::app
