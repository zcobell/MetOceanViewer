// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QList>
#include <QLocale>
#include <QObject>
#include <QString>

#include "mov/core/hwm.hpp"
#include "mov/core/units.hpp"
#include "mov/view/mark_payload.hpp"

namespace mov::app {

/// A class of a layer of marks as QML draws it: its disc's color and size.
/// Registered for QML by ui as the value type `markClass`.
class MarkClass {
  Q_GADGET
  /// Whether the model is dry there: a ring, without a color of the ramp.
  Q_PROPERTY(bool dry READ dry CONSTANT FINAL)
  /// Its place in Tokens.hwmClasses, 0 the lowest; -1 when dry.
  Q_PROPERTY(int ramp READ ramp CONSTANT FINAL)
  /// How many steps of size its disc has over the middle's
  /// (view::steps_from_middle).
  Q_PROPERTY(int steps READ steps CONSTANT FINAL)

 public:
  /// Dry.
  MarkClass() = default;
  explicit MarkClass(core::HwmCategory category) noexcept
      : category_{category} {}

  [[nodiscard]] core::HwmCategory category() const noexcept {
    return category_;
  }
  [[nodiscard]] bool dry() const noexcept {
    return category_ == core::HwmCategory::dry;
  }
  [[nodiscard]] int ramp() const noexcept;
  [[nodiscard]] int steps() const noexcept;

  friend bool operator==(const MarkClass&, const MarkClass&) = default;

 private:
  core::HwmCategory category_ = core::HwmCategory::dry;
};

/// A row of a layer's legend. Registered for QML by ui as `markLegendRow`.
struct MarkLegendRow {
  Q_GADGET
  Q_PROPERTY(mov::app::MarkClass markClass MEMBER mark_class FINAL)
  /// "−1.0 to −0.5 m", "dry in the model".
  Q_PROPERTY(QString range MEMBER range FINAL)
  /// How many marks it has: "14".
  Q_PROPERTY(QString count MEMBER count FINAL)
  /// Whether it has any.
  Q_PROPERTY(bool any MEMBER any FINAL)
  /// For a screen reader: "−1.0 to −0.5 m, 14 marks".
  Q_PROPERTY(QString spoken MEMBER spoken FINAL)

 public:
  MarkClass mark_class;
  QString range;
  QString count;
  bool any = false;
  QString spoken;

  friend bool operator==(const MarkLegendRow&, const MarkLegendRow&) = default;
};

/// The legend of `marks`: the eight classes from the lowest, then the dry
/// marks; breaks in `unit`.
[[nodiscard]] QList<MarkLegendRow> legend_of(const QLocale& locale,
                                             const view::MarkPayload& marks,
                                             core::LengthUnit unit);

}  // namespace mov::app
