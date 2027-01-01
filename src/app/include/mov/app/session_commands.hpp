// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <variant>

#include "mov/app/recent_sessions.hpp"
#include "mov/app/session_question.hpp"
#include "mov/app/sessions.hpp"

namespace mov::app {

class NotificationListModel;

/// The commands New, Open, Save and Save as, and the question that comes before
/// unsaved work is lost: at New, at Open and at Quit.
///
/// Sessions does what the commands say and asks nothing. Here is the user's
/// wish, and what is still to be settled before it is done:
///
///     startNew(), open...(), request_quit()
///        -> while a session is being saved, wait for its end
///        -> would something be lost that the user has not agreed to lose?
///           Then ask: Kind::SaveFirst, or DropFiles without changes
///             saveFirst()  saves, and goes on once that is done
///             discard()    goes on
///             giveUp()     ends the wish
///        -> do it
///
/// - What the user agrees to is what the question named. What they do after
///   that, while a file is saved or read, is asked about again.
/// - A wish whose question asked for a save ends when that save comes to
///   nothing: it fails or is cancelled, its file dialog is dismissed, or the
///   user does not let it replace another program's file. A wish that only
///   waits for a save under way goes on after it, however that ended, and asks
///   if it must.
/// - The last wish counts. Another one takes the place of one that waits.
/// - A session without a file of its own to write needs one from the user:
///   saveFileRequested, which saveTo() or saveDismissed() answers.
/// - A file that another program wrote since is not replaced before the user
///   says so: Kind::Replace, which replace() or giveUp() answers.
///
/// GUI thread. Registered for QML by ui as the uncreatable type
/// `SessionCommands`. Not final: QML's registration derives from it.
class SessionCommands : public QObject {
  Q_OBJECT
  /// "ivan.movs", with an asterisk behind it while it has changes that are not
  /// saved; "Untitled*" without a file, and empty while there is nothing to
  /// save either.
  Q_PROPERTY(QString title READ title NOTIFY titleChanged FINAL)
  /// question() is open.
  Q_PROPERTY(bool asking READ asking NOTIFY questionChanged FINAL)
  /// The question, or once it is closed the last one: its dialog takes a moment
  /// to go.
  Q_PROPERTY(mov::app::SessionQuestion question READ question NOTIFY
                 questionChanged FINAL)
  /// The file choosers' filters: sessions, then every file.
  Q_PROPERTY(QStringList nameFilters READ nameFilters CONSTANT FINAL)

 public:
  using Kind = SessionQuestion::Kind;
  using WishKind = SessionQuestion::WishKind;

  /// Each must outlive this.
  SessionCommands(Sessions& sessions, const RecentSessions& recent,
                  NotificationListModel& toasts, QObject* parent = nullptr);
  SessionCommands(const SessionCommands&) = delete;
  SessionCommands& operator=(const SessionCommands&) = delete;
  SessionCommands(SessionCommands&&) = delete;
  SessionCommands& operator=(SessionCommands&&) = delete;
  ~SessionCommands() override;

  [[nodiscard]] QString title() const;
  [[nodiscard]] bool asking() const noexcept { return asked_.open; }
  [[nodiscard]] const SessionQuestion& question() const noexcept {
    return asked_.question;
  }
  [[nodiscard]] static QStringList nameFilters();

  // ---- The commands ----
  Q_INVOKABLE void startNew();
  void open(std::filesystem::path file);
  /// The file chooser was accepted. Only a file on this computer.
  Q_INVOKABLE void openFile(const QUrl& file);
  Q_INVOKABLE void openRecent(const mov::app::RecentSession& session);
  Q_INVOKABLE void save();
  Q_INVOKABLE void saveAs();
  /// Whether the application may quit now: the user has agreed to lose what is
  /// not saved, or nothing would be lost. If not, this has asked, or waits for
  /// a save: quitReady() says when.
  [[nodiscard]] bool request_quit();
  /// As request_quit(), as the login session ends: nothing is asked, and what
  /// is not saved is lost. But a save under way is waited for, and quitReady()
  /// comes however that ended.
  [[nodiscard]] bool request_quit_unasked();

  // ---- The answer to saveFileRequested ----
  /// Whoever asked for the file has asked whether one there may be replaced.
  Q_INVOKABLE void saveTo(const QUrl& file);
  /// The user gave no file, or could not be asked for one.
  Q_INVOKABLE void saveDismissed();

  // ---- The answers to the question. One to a question that is not open does
  // nothing, so a dialog may give up its own however it closes ----
  Q_INVOKABLE void saveFirst();
  Q_INVOKABLE void discard();
  Q_INVOKABLE void replace();
  Q_INVOKABLE void giveUp(mov::app::SessionQuestion::Kind kind);

 Q_SIGNALS:
  void titleChanged();
  void questionChanged();
  /// Ask the user where to save, with `proposed` as the first answer.
  void saveFileRequested(const QUrl& proposed);
  /// The question was answered so that the application is to quit, now or once
  /// the session is saved.
  void quitAnswered();
  /// The application was not to quit, and may now.
  void quitReady();

 private:
  struct Wish {
    struct StartNew {};
    struct Open {
      std::filesystem::path file;
    };
    struct Quit {};
    /// The save that it asked for, if any.
    enum class Save : std::uint8_t {
      not_asked,
      /// It has not begun: the user may still have to say where.
      asked,
      being_written
    };

    std::variant<StartNew, Open, Quit> what;
    /// The user has agreed to lose this for it.
    std::optional<SessionLosses> agreed = std::nullopt;
    Save save = Save::not_asked;
    /// Nothing is asked for it (request_quit_unasked).
    bool unasked = false;
  };
  struct Asked {
    SessionQuestion question;
    /// What it named, for SaveFirst and DropFiles.
    std::optional<SessionLosses> losses;
    bool open = false;
  };

  [[nodiscard]] QString file_name() const;
  /// What would be lost now, but for what `agreed` covers.
  [[nodiscard]] std::optional<SessionLosses> not_agreed(
      const std::optional<SessionLosses>& agreed) const;
  void request(Wish wish);
  /// Does what the user wishes, if nothing has to be settled before.
  void go_on();
  /// Opens a question, about `losses` if it is about any.
  void ask(Kind kind, std::optional<SessionLosses> losses);
  /// Closes the question, if it is open and of `kind`. Whether it was.
  bool close_question(Kind kind);
  /// Closes the question before unsaved work is lost, and agrees to what it
  /// named. Whether it was open.
  [[nodiscard]] bool agree();
  /// The save that the wish asked for came to nothing while it was `at`.
  void end_wish(Wish::Save at);
  void on_save_started(Sessions::SaveStart start);
  void on_save_ended(Sessions::End end);
  [[nodiscard]] QUrl proposed_file() const;

  Sessions& sessions_;
  const RecentSessions& recent_;
  NotificationListModel& toasts_;
  std::optional<Wish> wish_;
  /// What may be lost at a quit that was agreed to, so that the question is not
  /// asked once more when the window closes.
  std::optional<SessionLosses> quit_agreed_;
  Asked asked_;
};

}  // namespace mov::app
