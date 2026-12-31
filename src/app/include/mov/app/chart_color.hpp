// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <QString>
#include <optional>
#include <variant>

#include "mov/view/compare_slot.hpp"
#include "mov/view/layer_color.hpp"
#include "mov/view/series_display.hpp"

namespace mov::app {

/// A slot's letter, "A" to "F".
[[nodiscard]] QString letter_of(view::CompareSlot slot);

/// Whose color a series has: its own part's in Details, its layer's where a run
/// is compared, its station's in compare. One value from the content to the two
/// that know the colors themselves, Tokens.seriesColor in QML and
/// ui::ChartPainter for an image; nobody between them looks inside for a color.
/// QML's name is `chartColor`, and `seriesColor` that of every role and
/// property that holds one.
///
/// Another kind of color is another alternative of Kind and its constructor.
/// The compiler then asks for its case here and in ChartPainter, and
/// tests/ui/test_tokens.cpp for the one in Tokens.
class ChartColor {
  Q_GADGET
  /// Which of Tokens' lists the color is in, by a name of its own: "series"
  /// (seriesColors), "compare" (compareSlots) or "layer" (projectPalette).
  Q_PROPERTY(QString palette READ palette FINAL)
  /// Its place in that list; -1 for a layer's color of the user's own.
  Q_PROPERTY(int index READ index FINAL)
  /// The user's own color, "#rrggbb"; empty otherwise.
  Q_PROPERTY(QString own READ own FINAL)
  /// Whether it is a compared station's, which is told by a letter too.
  /// `letter` means nothing if not.
  Q_PROPERTY(bool hasLetter READ has_letter FINAL)
  Q_PROPERTY(QString letter READ letter FINAL)

 public:
  using Kind =
      std::variant<view::SeriesColor, view::CompareSlot, view::LayerColor>;

  /// The first of the series colors: a value type of QML needs a default.
  constexpr ChartColor() noexcept = default;
  // Implicit: each of them is a series' color.
  constexpr ChartColor(view::SeriesColor color) noexcept : kind_{color} {}
  constexpr ChartColor(view::CompareSlot slot) noexcept : kind_{slot} {}
  constexpr ChartColor(view::LayerColor color) noexcept : kind_{color} {}

  [[nodiscard]] constexpr const Kind& kind() const noexcept { return kind_; }
  /// The compared station's; nullopt for any other color.
  [[nodiscard]] constexpr std::optional<view::CompareSlot> slot()
      const noexcept {
    const auto* const slot = std::get_if<view::CompareSlot>(&kind_);
    return slot != nullptr ? std::optional{*slot} : std::nullopt;
  }

  [[nodiscard]] QString palette() const;
  [[nodiscard]] int index() const;
  [[nodiscard]] QString own() const;
  [[nodiscard]] constexpr bool has_letter() const noexcept {
    return slot().has_value();
  }
  /// letter_of its slot; empty without one.
  [[nodiscard]] QString letter() const;

  friend constexpr bool operator==(const ChartColor&,
                                   const ChartColor&) = default;

 private:
  Kind kind_;
};

}  // namespace mov::app
