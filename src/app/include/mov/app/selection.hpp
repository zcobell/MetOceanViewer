// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <cstdint>
#include <optional>

#include "mov/view/layer_id.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::app {

/// The selected station, if any (docs/gui-design.md §1.3, §4.1, §5.5): one
/// view::StationRef, which names the station by its id, never by an index
/// into a catalog. So a refresh that replaces the catalog leaves the
/// selection as it was; whether its source still holds the station (the
/// ring, the label) is facts_of(...).at, whatever the source: a catalog or
/// a project layer (station_facts.hpp). The pointer, search, favorites and
/// recents select in C++ (QML holds no handles, §4.2); the pointer clears on
/// empty map, QML only by Esc and the panel's close button. Registered for QML
/// by ui as the uncreatable type `Selection`. GUI thread. Not final: QML's
/// registration derives from it.
class Selection : public QObject {
  Q_OBJECT
  /// Whether a station is selected.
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
    /// (MapMarks); a project station is selected, not flown to (G13).
    fly_to,
  };

  /// Selects `ref`; changed() unless it is selected already. With
  /// Reveal::fly_to, then revealRequested(), even when it was selected
  /// already: the user asked to see it. changed() always comes first, so a
  /// listener of both sees current() settled when the reveal arrives.
  void select(const view::StationRef& ref, Reveal reveal = Reveal::in_place);
  /// Clears the selection; changed() unless there was none.
  Q_INVOKABLE void clear();
  /// Project layer `layer` was removed: a station of it is no longer
  /// selected (ProjectLayerListModel::removed).
  void forget_layer(view::LayerId layer);

  [[nodiscard]] const std::optional<view::StationRef>& current()
      const noexcept {
    return current_;
  }
  [[nodiscard]] bool active() const noexcept { return current_.has_value(); }

 Q_SIGNALS:
  /// current() is another station, or none.
  void changed();
  /// select() asked the map to fly to current() (Reveal::fly_to).
  void revealRequested();

 private:
  std::optional<view::StationRef> current_;
};

}  // namespace mov::app
