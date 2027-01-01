// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QList>
#include <QLocale>
#include <QObject>
#include <QString>
#include <algorithm>

#include "mov/core/hwm.hpp"
#include "mov/core/units.hpp"
#include "mov/view/hwm_payload.hpp"

namespace mov::app {

/// A class of a layer of marks as QML draws it: its disc's color and size.
/// Registered for QML by ui as the value type `hwmClass`.
class HwmClass {
  Q_GADGET
  /// Whether the model is dry there: a ring, without a color of the ramp.
  Q_PROPERTY(bool dry READ dry CONSTANT FINAL)
  /// Its place in Tokens.hwmClasses, 0 the lowest; -1 when dry.
  Q_PROPERTY(int ramp READ ramp CONSTANT FINAL)
  /// Its disc's size as a share of the largest one's (view::hwm_size_share).
  Q_PROPERTY(double share READ share CONSTANT FINAL)

 public:
  /// Dry.
  HwmClass() = default;
  explicit HwmClass(core::HwmCategory category) noexcept
      : category_{category} {}

  [[nodiscard]] core::HwmCategory category() const noexcept {
    return category_;
  }
  [[nodiscard]] bool dry() const noexcept {
    return category_ == core::HwmCategory::dry;
  }
  [[nodiscard]] int ramp() const noexcept;
  [[nodiscard]] double share() const noexcept;

  friend bool operator==(const HwmClass&, const HwmClass&) = default;

 private:
  core::HwmCategory category_ = core::HwmCategory::dry;
};

/// A row of a layer's legend. Registered for QML by ui as `hwmLegendRow`.
struct HwmLegendRow {
  Q_GADGET
  Q_PROPERTY(mov::app::HwmClass hwmClass MEMBER hwm_class FINAL)
  /// "−1.0 to −0.5 m", "dry in the model".
  Q_PROPERTY(QString range MEMBER range FINAL)
  /// How many marks it has: "14".
  Q_PROPERTY(QString count MEMBER count FINAL)
  /// Whether it has any.
  Q_PROPERTY(bool any MEMBER any FINAL)
  /// The length of its bar in the plot: its count as a share of the most
  /// frequent class', which has 1. The dry marks have no class and no bar: 0.
  Q_PROPERTY(double barShare MEMBER bar_share FINAL)
  /// For a screen reader: "−1.0 to −0.5 m, 14 marks".
  Q_PROPERTY(QString spoken MEMBER spoken FINAL)

 public:
  HwmClass hwm_class;
  QString range;
  QString count;
  bool any = false;
  double bar_share = 0.0;
  QString spoken;

  /// How long its bar is where the longest has `room`, but `least` for one mark
  /// among many; 0 for a class without any.
  [[nodiscard]] Q_INVOKABLE double barLength(double room, double least) const {
    return any ? std::max(least, room * bar_share) : 0.0;
  }

  friend bool operator==(const HwmLegendRow&, const HwmLegendRow&) = default;
};

/// The legend of `marks`: the eight classes from the lowest, then the dry
/// marks; breaks in `unit`.
[[nodiscard]] QList<HwmLegendRow> legend_of(const QLocale& locale,
                                            const view::HwmPayload& marks,
                                            core::LengthUnit unit);

}  // namespace mov::app
