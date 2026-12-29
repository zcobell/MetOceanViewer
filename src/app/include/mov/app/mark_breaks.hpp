// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <QString>
#include <QStringList>
#include <cstddef>
#include <expected>
#include <optional>
#include <vector>

#include "mov/app/mark_legend.hpp"
#include "mov/core/hwm.hpp"
#include "mov/core/units.hpp"

namespace mov::app {

/// The seven breaks of error classes as the user types them, in the unit of a
/// file of high-water marks (docs/phase6-design.md §4.1), and why one of them
/// cannot be right. The "Classes…" dialog has one (MarkClassesForm), and so has
/// Add data's pane (MarksOptions).
///
/// A field that was not edited keeps the break it was filled with, of which it
/// shows three decimals.
///
/// Registered for QML by ui as the uncreatable type `MarkBreaks`. GUI thread.
/// Not final: QML's registration derives from it.
class MarkBreaks : public QObject {
  Q_OBJECT
  /// The breaks as typed, lowest first; empty before fill().
  Q_PROPERTY(QStringList texts READ texts NOTIFY changed FINAL)
  /// The unit they are in: "m", "ft".
  Q_PROPERTY(QString unit READ unit NOTIFY changed FINAL)
  /// The first field that cannot be right, -1 for none, and why.
  Q_PROPERTY(int problemAt READ problemAt NOTIFY changed FINAL)
  Q_PROPERTY(QString problem READ problem NOTIFY changed FINAL)

 public:
  explicit MarkBreaks(QObject* parent = nullptr);
  MarkBreaks(const MarkBreaks&) = delete;
  MarkBreaks& operator=(const MarkBreaks&) = delete;
  MarkBreaks(MarkBreaks&&) = delete;
  MarkBreaks& operator=(MarkBreaks&&) = delete;
  ~MarkBreaks() override;

  /// Shows the breaks of `classes`, of a file whose heights are in `unit`.
  void fill(const core::ErrorClasses& classes, core::MarkUnit unit);
  /// Shows none.
  void clear();
  /// The classes entered; none before fill(), or while there is a problem.
  [[nodiscard]] std::optional<core::ErrorClasses> classes() const;

  /// Types `text` into field `index`.
  Q_INVOKABLE void type(int index, const QString& text);
  /// Enters core::ErrorClasses' own for the unit (decision 54).
  Q_INVOKABLE void reset();
  /// The class below break `index`, or, at the count of breaks, the highest;
  /// dry for another index.
  Q_INVOKABLE [[nodiscard]] mov::app::MarkClass classAt(int index) const;

  [[nodiscard]] QStringList texts() const;
  [[nodiscard]] QString unit() const;
  [[nodiscard]] int problemAt() const;
  [[nodiscard]] QString problem() const;

 Q_SIGNALS:
  /// Any of the above.
  void changed();
  /// The user changed them: after type() and reset(), not after fill().
  void edited();

 private:
  struct Field {
    QString text;
    /// The break that `text` shows, until it is typed over.
    std::optional<core::Length> exact;
  };
  /// Why a field cannot be right.
  struct Problem {
    std::size_t at;
    QString why;
  };
  using Entered = std::expected<core::ErrorClasses, Problem>;

  /// None before fill().
  [[nodiscard]] std::optional<Entered> entered() const;
  [[nodiscard]] std::optional<Problem> fault() const;

  /// Before fill(), of no meaning: there are no fields.
  core::MarkUnit unit_ = core::MarkUnit::meter;
  /// None, or one for each break.
  std::vector<Field> fields_;
};

}  // namespace mov::app
