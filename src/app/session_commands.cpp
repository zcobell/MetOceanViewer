// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/session_commands.hpp"

#include <QObject>
#include <QStandardPaths>
#include <QString>
#include <QStringList>
#include <QStringView>
#include <QUrl>
#include <expected>
#include <filesystem>
#include <optional>
#include <string>
#include <utility>
#include <variant>

#include "mov/app/message.hpp"
#include "mov/app/notification_list_model.hpp"
#include "mov/app/recent_sessions.hpp"
#include "mov/app/session_question.hpp"
#include "mov/app/session_words.hpp"
#include "mov/app/sessions.hpp"
#include "mov/app/to_qstring.hpp"
#include "mov/app/toast.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/io/file_type.hpp"
#include "mov/view/add_data.hpp"

namespace mov::app {

namespace {

using WishKind = SessionQuestion::WishKind;

/// Whether a path's own string can be told as text. On Windows it may hold half
/// of a surrogate pair, and then neither the window nor the settings could name
/// the file. Elsewhere it is bytes, whose strange ones we write as escapes.
template <class Char>
[[nodiscard]] bool is_text(const std::basic_string<Char>& path) noexcept {
  if constexpr (sizeof(Char) == 1) {
    return true;
  } else {
    return QStringView{path}.isValidUtf16();
  }
}

/// The path that a file dialog gave, or why there is none.
[[nodiscard]] std::expected<std::filesystem::path, session_words::NoFile>
local_path(const QUrl& file) {
  if (not file.isLocalFile()) {
    return std::unexpected{session_words::NoFile::elsewhere};
  }
  const QString path = file.toLocalFile();
  if (not path.isValidUtf16()) {
    return std::unexpected{session_words::NoFile::no_text};
  }
  return std::filesystem::path{path.toStdU16String()};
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
      sessions_.has_file() ? file_name() : QStringLiteral("Untitled");
  return changed ? name + u'*' : name;
}

QString SessionCommands::file_name() const {
  return path_of(sessions_.file())
      .transform(session_words::name_of)
      .value_or(QString{});
}

QStringList SessionCommands::nameFilters() {
  const view::FileKindInfo& kind = view::file_kind(io::FileType::session);
  return {QStringLiteral("%1 (%2)").arg(to_qstring(kind.label),
                                        to_qstring(kind.patterns)),
          QStringLiteral("All files (*)")};
}

// ---- The wish ----

void SessionCommands::startNew() { request({.what = Wish::StartNew{}}); }

void SessionCommands::open(std::filesystem::path file) {
  if (is_text(file.native())) {
    request({.what = Wish::Open{.file = std::move(file)}});
  } else {
    toasts_.post(
        error_toast(session_words::not_opened(session_words::NoFile::no_text)));
  }
}

void SessionCommands::openFile(const QUrl& file) {
  if (auto path = local_path(file)) {
    open(*std::move(path));
  } else {
    toasts_.post(error_toast(session_words::not_opened(path.error())));
  }
}

void SessionCommands::openRecent(const RecentSession& session) {
  open(session.file);
}

bool SessionCommands::request_quit() {
  if (not sessions_.saving() and not not_agreed(quit_agreed_)) {
    return true;
  }
  request({.what = Wish::Quit{}});
  return false;
}

bool SessionCommands::request_quit_unasked() {
  if (not sessions_.saving()) {
    return true;
  }
  request({.what = Wish::Quit{}, .unasked = true});
  return false;
}

void SessionCommands::request(Wish wish) {
  quit_agreed_.reset();
  wish_ = std::move(wish);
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
  if (not wish_->unasked) {
    if (auto losses = not_agreed(wish_->agreed)) {
      wish_->save = Wish::Save::not_asked;
      const Kind kind = losses->changed ? Kind::SaveFirst : Kind::DropFiles;
      ask(kind, std::move(losses));
      return;
    }
  }
  // Taken first: what is done may bring another.
  const Wish wish = *std::exchange(wish_, std::nullopt);
  close_question(asked_.question.kind);
  std::visit(core::Overloaded{
                 // Neither is refused: nothing is being saved.
                 [this](const Wish::StartNew&) {
                   static_cast<void>(sessions_.start_new());
                 },
                 [this, &wish](const Wish::Open& open) {
                   static_cast<void>(sessions_.open(open.file, wish.agreed));
                 },
                 [this, &wish](const Wish::Quit&) {
                   quit_agreed_ = wish.agreed;
                   Q_EMIT quitReady();
                 }},
             wish.what);
}

void SessionCommands::end_wish(Wish::Save at) {
  if (wish_ and wish_->save == at) {
    wish_.reset();
  }
}

// ---- The question ----

void SessionCommands::ask(Kind kind, std::optional<SessionLosses> losses) {
  // Of a Replace, what the question before it named, whose dialog still goes.
  const auto& named = losses or not wish_ ? losses : wish_->agreed;
  SessionQuestion question{
      .kind = kind,
      .wish = WishKind::Nothing,
      .wishFileName = {},
      .fileName = file_name(),
      .needsFile = not std::holds_alternative<SavedIn>(sessions_.file()),
      .addingFiles = named ? static_cast<int>(named->files.size()) : 0};
  if (wish_) {
    std::visit(
        core::Overloaded{
            [&question](const Wish::StartNew&) {
              question.wish = WishKind::StartNew;
            },
            [&question](const Wish::Open& open) {
              question.wish = WishKind::Open;
              question.wishFileName = session_words::name_of(open.file);
            },
            [&question](const Wish::Quit&) { question.wish = WishKind::Quit; }},
        wish_->what);
  }
  asked_ = {.question = std::move(question),
            .losses = std::move(losses),
            .open = true};
  Q_EMIT questionChanged();
}

bool SessionCommands::close_question(Kind kind) {
  if (not asked_.open or asked_.question.kind != kind) {
    return false;
  }
  asked_.open = false;
  Q_EMIT questionChanged();
  return true;
}

bool SessionCommands::agree() {
  // The wish last: whoever hears of the answer may have given it up.
  if (not(close_question(Kind::SaveFirst) or close_question(Kind::DropFiles)) or
      not wish_) {
    return false;
  }
  wish_->agreed = asked_.losses;
  return true;
}

void SessionCommands::saveFirst() {
  // Nothing of DropFiles can be saved.
  if (asked_.question.kind != Kind::SaveFirst or not agree() or not wish_) {
    return;
  }
  wish_->save = Wish::Save::asked;
  if (asked_.question.wish == WishKind::Quit) {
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
  if (asked_.question.wish == WishKind::Quit) {
    Q_EMIT quitAnswered();
  }
  go_on();
}

void SessionCommands::replace() {
  if (close_question(Kind::Replace)) {
    if (auto file = path_of(sessions_.file())) {
      on_save_started(sessions_.save_as(*std::move(file)));
    }
  }
}

void SessionCommands::giveUp(Kind kind) {
  if (not close_question(kind)) {
    return;
  }
  if (kind == Kind::Replace) {
    // Given up is the save.
    end_wish(Wish::Save::being_written);
    go_on();
  } else {
    wish_.reset();
  }
}

// ---- Saving ----

void SessionCommands::save() { on_save_started(sessions_.save()); }

void SessionCommands::saveAs() { Q_EMIT saveFileRequested(proposed_file()); }

void SessionCommands::saveTo(const QUrl& file) {
  auto path = local_path(file);
  if (path) {
    on_save_started(sessions_.save_as(*std::move(path)));
  } else {
    end_wish(Wish::Save::asked);
    toasts_.post(error_toast(session_words::not_saved(path.error())));
  }
}

void SessionCommands::saveDismissed() { end_wish(Wish::Save::asked); }

void SessionCommands::on_save_started(Sessions::SaveStart start) {
  switch (start) {
    case Sessions::SaveStart::started:  // on_save_ended
      if (wish_ and wish_->save == Wish::Save::asked) {
        wish_->save = Wish::Save::being_written;
      }
      break;
    case Sessions::SaveStart::needs_path:
      saveAs();
      break;
    case Sessions::SaveStart::refused:
      end_wish(Wish::Save::asked);
      break;
  }
}

void SessionCommands::on_save_ended(Sessions::End end) {
  switch (end) {
    case Sessions::End::done:
      break;
    case Sessions::End::failed:
      end_wish(Wish::Save::being_written);
      break;
    case Sessions::End::changed_on_disk:
      if (not wish_ or not wish_->unasked) {
        ask(Kind::Replace, std::nullopt);
        return;
      }
      break;
  }
  go_on();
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
      here.or_else([this] { return recent_.last(); })
          .transform([](const auto& last) { return last.parent_path(); })
          .value_or(std::filesystem::path{QStandardPaths::writableLocation(
                                              QStandardPaths::DocumentsLocation)
                                              .toStdU16String()});
  return QUrl::fromLocalFile(
      QString::fromStdU16String((folder / name).u16string()));
}

}  // namespace mov::app
