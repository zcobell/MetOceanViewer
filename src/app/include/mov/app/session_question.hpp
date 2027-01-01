// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <QString>
#include <QtCore/QtTypes>

namespace mov::app {

/// A question of SessionCommands, with all that its dialog says: one value, as
/// it was when it was asked. Registered for QML by ui as `sessionQuestion`, its
/// enumerators as `SessionQuestion.SaveFirst` and so on.
struct SessionQuestion {
  Q_GADGET
  Q_PROPERTY(Kind kind MEMBER kind FINAL)
  Q_PROPERTY(WishKind wish MEMBER wish FINAL)
  Q_PROPERTY(QString wishFileName MEMBER wishFileName FINAL)
  Q_PROPERTY(QString fileName MEMBER fileName FINAL)
  Q_PROPERTY(bool needsFile MEMBER needsFile FINAL)
  Q_PROPERTY(int addingFiles MEMBER addingFiles FINAL)

 public:
  enum class Kind : quint8 {
    /// The work is not saved.
    SaveFirst,
    /// It is, but files are still being added to it.
    DropFiles,
    /// Another program has changed the session's file, which a save would
    /// replace.
    Replace
  };
  Q_ENUM(Kind)
  enum class WishKind : quint8 { Nothing, StartNew, Open, Quit };
  Q_ENUM(WishKind)

  Kind kind = Kind::SaveFirst;
  /// What waits for the answer.
  WishKind wish = WishKind::Nothing;
  /// The file that WishKind::Open opens; else empty.
  QString wishFileName;
  /// The session's file; empty without one.
  QString fileName;
  /// A save asks for a file first.
  bool needsFile = false;
  /// How many files are still being added to the session, which would not be in
  /// it.
  int addingFiles = 0;

  friend bool operator==(const SessionQuestion&,
                         const SessionQuestion&) = default;
};

}  // namespace mov::app
