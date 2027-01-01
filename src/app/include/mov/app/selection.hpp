// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <cstdint>
#include <optional>

#include "mov/view/hwm_ref.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::app {

/// The selected station or high-water mark, if any: one view::Selected, which
/// names a station by its id, never by an index into a catalog. So a refresh
/// that replaces the catalog leaves the selection as it was; whether its source
/// still holds the station (the ring, the label) is facts_of(...).at, whatever
/// the source: a catalog or a project layer (station_facts.hpp). The pointer,
/// search, favorites and recents select in C++ (QML holds no handles); the
/// pointer clears on empty map, QML only by Esc and the panel's close button.
/// Registered for QML by ui as the uncreatable type `Selection`. GUI thread.
/// Not final: QML's registration derives from it.
class Selection : public QObject {
  Q_OBJECT
  /// Whether a station or a mark is selected.
  Q_PROPERTY(bool active READ active NOTIFY changed FINAL)

 public:
  using QObject::QObject;
  Selection(const Selection&) = delete;
  Selection& operator=(const Selection&) = delete;
  Selection(Selection&&) = delete;
  Selection& operator=(Selection&&) = delete;
  ~Selection() override;

  /// How a selection moves the map.
  enum class Reveal : std::uint8_t {
    /// It does not: the station was picked on the map, so it is in view.
    in_place,
    /// It flies to the station (docs/gui-design.md §5.5): a selection made
    /// away from the map (search, favorites, recents). A catalog station
    /// whose layer is not installed yet (a recent chosen during the
    /// startup) is flown to when its provider's layer installs with it
    /// (MapMarks).
    fly_to,
  };

  /// Selects `ref`, a station or a high-water mark, for the user, who asked to
  /// see it: changed() unless it is selected already, then chosen(), and with
  /// Reveal::fly_to revealRequested(), these even when it was selected already.
  /// changed() always comes first, so a listener of the others too sees
  /// current() settled when they arrive.
  void select(view::Selected ref, Reveal reveal = Reveal::in_place);
  /// Selects `ref` as a session has it: changed() only, since the user did not
  /// ask for it just now. So it neither moves the map nor counts as a station
  /// that the user looked for (Recents).
  void restore(view::Selected ref);
  /// Clears the selection; changed() unless there was none.
  Q_INVOKABLE void clear();
  /// Project layer `layer` was removed: a station or a mark of it is no longer
  /// selected (ProjectLayerListModel::removed).
  void forget_layer(view::LayerId layer);
  /// The same for every project layer (ProjectLayerListModel::replaced).
  void forget_layers();

  [[nodiscard]] const std::optional<view::Selected>& current() const noexcept {
    return current_;
  }
  /// The selected station; nullopt for a mark, too: what fetches, compares or
  /// remembers stations asks this. A copy: a selection it leads to may change
  /// current().
  [[nodiscard]] std::optional<view::StationRef> station() const {
    return view::selected_station(current_);
  }
  /// The selected mark; nullopt for a station, too.
  [[nodiscard]] std::optional<view::HwmRef> mark() const {
    return view::selected_mark(current_);
  }
  [[nodiscard]] bool active() const noexcept { return current_.has_value(); }

 Q_SIGNALS:
  /// current() is another station or mark, or none.
  void changed();
  /// The user asked to see current(), by select(): on the map, in a list, by
  /// search. It may have been selected before.
  void chosen();
  /// select() asked the map to fly to current() (Reveal::fly_to).
  void revealRequested();

 private:
  std::optional<view::Selected> current_;
};

}  // namespace mov::app
