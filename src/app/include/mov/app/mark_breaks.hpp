// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <QString>
#include <QStringList>
#include <optional>

#include "mov/app/mark_legend.hpp"
#include "mov/core/hwm.hpp"
#include "mov/view/class_limits.hpp"

namespace mov::app {

/// The seven limits between the classes of error as the user types them
/// (view::ClassLimits), for QML, and why one of them cannot be right. The
/// "Classes…" dialog has one (MarkClassesForm), and so has Add data's pane
/// (MarksOptions).
///
/// A field that was not edited shows its break with three decimals.
///
/// Registered for QML by ui as the uncreatable type `MarkBreaks`. GUI thread.
/// Not final: QML's registration derives from it.
class MarkBreaks : public QObject {
  Q_OBJECT
  /// The limits as typed, lowest first; empty while it has none.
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

  /// Has `limits` to edit, or none.
  void show(std::optional<view::ClassLimits> limits);
  [[nodiscard]] const std::optional<view::ClassLimits>& limits()
      const noexcept {
    return limits_;
  }
  /// The classes entered; nullopt without limits, and while one is wrong.
  [[nodiscard]] std::optional<core::ErrorClasses> classes() const;

  /// Types `text` into field `index`.
  Q_INVOKABLE void type(int index, const QString& text);
  /// Enters core::ErrorClasses' own for the unit.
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
  /// The user changed them: after type() and reset(), not after show().
  void edited();

 private:
  [[nodiscard]] std::optional<view::LimitProblem> fault() const;

  std::optional<view::ClassLimits> limits_;
};

}  // namespace mov::app
