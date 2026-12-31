// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <QtCore/QtTypes>
#include <filesystem>
#include <optional>
#include <variant>

#include "mov/app/sessions.hpp"

namespace mov::app {

class NotificationListModel;
class RecentSessions;

/// The commands New, Open, Save and Save as, and the question that comes before
/// unsaved work is lost: at New, at Open and at Quit.
///
/// Sessions does what the commands say and asks nothing. Here is what the user
/// wants next, and what is still to be settled before it is done:
///
///     startNew(), open...(), may_quit()
///        -> while a session is being saved, wait for its end
///        -> would something be lost? Then ask: Question::SaveFirst
///             saveFirst()  saves, and goes on once that is done
///             discard()    goes on
///             giveUp()     nothing comes next
///        -> do it
///
/// - A save that fails, that is cancelled, or whose file dialog is dismissed
///   ends what waited for it: New, Open and Quit are not done.
/// - The last wish counts. Another one takes the place of one that waits.
/// - What the user changes while it waits is asked about too.
/// - A session without a file of its own to write needs one from the user:
///   saveFileRequested, which saveTo() or dropFile() answers.
/// - A file that another program wrote since is not replaced before the user
///   says so: Question::Replace, which replace() or giveUp() answers.
///
/// GUI thread. Registered for QML by ui as the uncreatable type
/// `SessionCommands`. Not final: QML's registration derives from it.
class SessionCommands : public QObject {
  Q_OBJECT
  /// "ivan.movs", with an asterisk behind it while it has changes that are not
  /// saved; "Untitled*" without a file, and empty while there is nothing to
  /// save either.
  Q_PROPERTY(QString title READ title NOTIFY titleChanged FINAL)
  /// The session's file; empty without one.
  Q_PROPERTY(QString fileName READ fileName NOTIFY titleChanged FINAL)
  /// A save asks for a file first.
  Q_PROPERTY(bool needsFile READ needsFile NOTIFY titleChanged FINAL)
  Q_PROPERTY(Question question READ question NOTIFY questionChanged FINAL)
  /// What waits for the answer to the question.
  Q_PROPERTY(Next next READ next NOTIFY questionChanged FINAL)
  /// The file that Next::Open opens.
  Q_PROPERTY(
      QString nextFileName READ nextFileName NOTIFY questionChanged FINAL)
  /// The file choosers' filters: sessions, then every file.
  Q_PROPERTY(QStringList nameFilters READ nameFilters CONSTANT FINAL)

 public:
  enum class Question : quint8 { NoQuestion, SaveFirst, Replace };
  Q_ENUM(Question)
  enum class Next : quint8 { Nothing, StartNew, Open, Quit };
  Q_ENUM(Next)

  /// Each must outlive this.
  SessionCommands(Sessions& sessions, const RecentSessions& recent,
                  NotificationListModel& toasts, QObject* parent = nullptr);
  SessionCommands(const SessionCommands&) = delete;
  SessionCommands& operator=(const SessionCommands&) = delete;
  SessionCommands(SessionCommands&&) = delete;
  SessionCommands& operator=(SessionCommands&&) = delete;
  ~SessionCommands() override;

  [[nodiscard]] QString title() const;
  [[nodiscard]] QString fileName() const;
  [[nodiscard]] bool needsFile() const noexcept;
  [[nodiscard]] Question question() const noexcept { return question_; }
  [[nodiscard]] Next next() const noexcept;
  [[nodiscard]] QString nextFileName() const;
  [[nodiscard]] static QStringList nameFilters();

  // ---- The commands ----
  Q_INVOKABLE void startNew();
  void open(std::filesystem::path file);
  /// The file chooser was accepted. Only a file of this computer.
  Q_INVOKABLE void openFile(const QUrl& file);
  /// A row of RecentSessions.
  Q_INVOKABLE void openRecent(int row);
  Q_INVOKABLE void save();
  Q_INVOKABLE void saveAs();
  /// The user has agreed to lose what is not saved, or nothing would be lost.
  /// If not, this has asked, or waits for a save: quitReady() says when.
  [[nodiscard]] bool may_quit();

  // ---- The answer to saveFileRequested ----
  /// Whoever asked for the file has asked whether one there may be replaced.
  Q_INVOKABLE void saveTo(const QUrl& file);
  Q_INVOKABLE void dropFile();

  // ---- The answers to the question. One to a question that is not open does
  // nothing, so a dialog may give up its own however it closes ----
  Q_INVOKABLE void saveFirst();
  Q_INVOKABLE void discard();
  Q_INVOKABLE void replace();
  Q_INVOKABLE void giveUp(mov::app::SessionCommands::Question question);

 Q_SIGNALS:
  void titleChanged();
  void questionChanged();
  /// Ask the user where to save, with `proposed` as the first answer.
  void saveFileRequested(const QUrl& proposed);
  /// The question was answered so that the application is to quit, now or once
  /// the session is saved.
  void quitAnswered();
  /// may_quit() said no, and is true now.
  void quitReady();

 private:
  struct StartNewNext {};
  struct OpenNext {
    std::filesystem::path file;
  };
  struct QuitNext {};
  using NextStep = std::variant<StartNewNext, OpenNext, QuitNext>;

  void request(NextStep next);
  /// Does what comes next, if nothing has to be settled before.
  void go_on();
  void ask(Question question);
  /// Takes the open question away, if it is `question`. Whether it was.
  [[nodiscard]] bool answer(Question question);
  void drop_next();
  void on_save_started(Sessions::SaveStart start);
  void on_save_ended(Sessions::End end);
  [[nodiscard]] QUrl proposed_file() const;

  Sessions& sessions_;
  const RecentSessions& recent_;
  NotificationListModel& toasts_;
  std::optional<NextStep> next_;
  Question question_ = Question::NoQuestion;
};

}  // namespace mov::app
