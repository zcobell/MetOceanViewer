// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <QString>
#include <QVariant>

#include "mov/app/layer_color.hpp"
#include "mov/app/station_choices.hpp"
#include "mov/app/station_facts.hpp"

namespace mov::app {

class CompareSet;
class Selection;

/// The other stations at the selected station's place on the ground
/// (view::at_one_place), for Details' "Also here" (docs/gui-design.md §4.7,
/// decision 161): of every catalog and project layer, the hidden ones too. By
/// source, the projects' first and then as the map stacks them, and by name.
/// Worked out again when the selection, a catalog or the project layers change.
/// Registered for QML by ui as the uncreatable type `AlsoHere`. GUI thread. Not
/// final: QML's registration derives from it.
class AlsoHere : public QObject {
  Q_OBJECT
  Q_PROPERTY(mov::app::StationChoices* rows READ rows CONSTANT FINAL)
  // The first of them, for the one button that is enough for a single one.
  Q_PROPERTY(QString firstSource READ firstSource NOTIFY changed FINAL)
  Q_PROPERTY(
      mov::app::LayerColor firstColor READ firstColor NOTIFY changed FINAL)
  /// "NDBC PILL1 · Fixed stations".
  Q_PROPERTY(QString firstDetail READ firstDetail NOTIFY changed FINAL)

 public:
  AlsoHere(StationSources sources, Selection& selection, CompareSet& compared,
           QObject* parent = nullptr);
  AlsoHere(const AlsoHere&) = delete;
  AlsoHere& operator=(const AlsoHere&) = delete;
  AlsoHere(AlsoHere&&) = delete;
  AlsoHere& operator=(AlsoHere&&) = delete;
  ~AlsoHere() override;

  /// Selects row `row`'s station; the map stays where it is.
  Q_INVOKABLE void choose(int row);
  /// Adds it to the comparison or takes it out.
  Q_INVOKABLE void toggleCompared(int row);

  [[nodiscard]] StationChoices* rows() noexcept { return &rows_; }
  [[nodiscard]] QString firstSource() const;
  [[nodiscard]] LayerColor firstColor() const;
  [[nodiscard]] QString firstDetail() const;

 Q_SIGNALS:
  void changed();

 private:
  void update();
  [[nodiscard]] QVariant first(StationChoices::Role role) const;

  StationSources sources_;
  Selection& selection_;
  CompareSet& set_;
  StationChoices rows_;
};

}  // namespace mov::app
