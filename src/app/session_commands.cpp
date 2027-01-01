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

SessionCommands::Next SessionCommands::next() const {
  if (not wish_) {
    return Next::Nothing;
  }
  return std::visit(
      core::Overloaded{[](const StartNewNext&) { return Next::StartNew; },
                       [](const OpenNext&) { return Next::Open; },
                       [](const QuitNext&) { return Next::Quit; }},
      wish_->what);
}

QString SessionCommands::nextFileName() const {
  const auto* const open =
      wish_ ? std::get_if<OpenNext>(&wish_->what) : nullptr;
  return open != nullptr ? session_words::name_of(open->file) : QString{};
}

int SessionCommands::addingFiles() const noexcept {
  return named_ ? static_cast<int>(named_->files.size()) : 0;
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
  if (not sessions_.saving() and not not_agreed(quit_agreed_)) {
    return true;
  }
  request(QuitNext{});
  return false;
}

void SessionCommands::request(NextStep next) {
  quit_agreed_.reset();
  wish_ = Wish{
      .what = std::move(next), .agreed = std::nullopt, .saves_first = false};
  go_on();
}

std::optional<SessionLosses> SessionCommands::not_agreed(
    const std::optional<SessionLosses>& agreed) const {
  auto now = sessions_.at_stake();
  return now and agreed and agreed->covers(*now) ? std::nullopt
                                                 : std::move(now);
}

void SessionCommands::go_on() {
  if (not wish_ or sessions_.saving()) {
    return;
  }
  if (auto losses = not_agreed(wish_->agreed)) {
    const bool changed = losses->changed;
    named_ = std::move(losses);
    ask(changed ? Question::SaveFirst : Question::DropFiles);
    return;
  }
  static_cast<void>(answer(question_));
  // Taken first: what is done may ask for something else.
  const auto wish = std::exchange(wish_, std::nullopt);
  if (not wish) {
    return;
  }
  std::visit(
      core::Overloaded{// Neither is refused: nothing is being saved.
                       [this](const StartNewNext&) {
                         static_cast<void>(sessions_.start_new());
                       },
                       [this, &may_go = wish->agreed](const OpenNext& open) {
                         static_cast<void>(sessions_.open(open.file, may_go));
                       },
                       [this, &may_go = wish->agreed](const QuitNext&) {
                         quit_agreed_ = may_go;
                         Q_EMIT quitReady();
                       }},
      wish->what);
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

bool SessionCommands::agree() {
  // The wish last: whoever hears of the answer may have given it up.
  if (not(answer(Question::SaveFirst) or answer(Question::DropFiles)) or
      not wish_) {
    return false;
  }
  wish_->agreed = named_;
  return true;
}

void SessionCommands::saveFirst() {
  // Nothing of DropFiles can be saved.
  if (question_ != Question::SaveFirst or not agree() or not wish_) {
    return;
  }
  wish_->saves_first = true;
  if (next() == Next::Quit) {
    Q_EMIT quitAnswered();
  }
  if (sessions_.opening()) {
    sessions_.cancel();  // while one is opened none is saved
  }
  save();
}

void SessionCommands::discard() {
  if (not agree()) {
    return;
  }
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
    wish_.reset();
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
  end_wish_that_saves();
  toasts_.post(error_toast(session_words::no_file_to_save()));
}

void SessionCommands::dropFile() { end_wish_that_saves(); }

void SessionCommands::end_wish_that_saves() {
  if (wish_ and wish_->saves_first) {
    wish_.reset();
  }
}

void SessionCommands::on_save_started(Sessions::SaveStart start) {
  switch (start) {
    case Sessions::SaveStart::started:
      break;  // on_save_ended
    case Sessions::SaveStart::needs_path:
      saveAs();
      break;
    case Sessions::SaveStart::refused:
      end_wish_that_saves();
      break;
  }
}

void SessionCommands::on_save_ended(Sessions::End end) {
  switch (end) {
    case Sessions::End::done:
      go_on();
      break;
    case Sessions::End::failed:
      end_wish_that_saves();
      go_on();
      break;
    case Sessions::End::changed_on_disk:
      ask(Question::Replace);
      break;
  }
}

QUrl SessionCommands::proposed_file() const {
  const auto here = path_of(sessions_.file());
  // Over a file that was opened in part goes nothing.
  const bool in_part = std::holds_alternative<OpenedInPart>(sessions_.file());
  const std::filesystem::path name =
      here.transform([in_part](const std::filesystem::path& file) {
            return in_part ? file.stem().concat(" copy.movs") : file.filename();
          })
          .value_or("Untitled.movs");
  const std::filesystem::path folder =
      here.or_else([this] { return recent_.file(0); })
          .transform([](const auto& last) { return last.parent_path(); })
          .value_or(std::filesystem::path{QStandardPaths::writableLocation(
                                              QStandardPaths::DocumentsLocation)
                                              .toStdU16String()});
  return QUrl::fromLocalFile(
      QString::fromStdU16String((folder / name).u16string()));
}

}  // namespace mov::app
