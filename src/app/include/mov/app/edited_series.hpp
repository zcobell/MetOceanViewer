// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QString>
#include <QStringList>
#include <cstddef>
#include <optional>

#include "mov/core/meta.hpp"
#include "mov/core/series_settings.hpp"
#include "mov/view/layer_id.hpp"

namespace mov::app {

class LayerKey;
class ProjectLayerListModel;
class StationLayer;

/// Which layer a dialog edits, and which of the layer's series it shows: what
/// ShiftForm and UnitsForm have in common. It names the layer by its id, so it
/// has none once the layer is gone. GUI thread.
class EditedSeries {
 public:
  /// `layers` must outlive it.
  explicit EditedSeries(const ProjectLayerListModel& layers) noexcept
      : layers_{&layers} {}

  /// Takes the layer and its first series; false, and nothing changes, for one
  /// that is not there or has no stations.
  bool open(const LayerKey& layer);
  void close() noexcept;
  /// Shows series `column` of the layer; whether that is another one.
  bool choose(int column);

  /// The layer that was opened, also when it is gone.
  [[nodiscard]] const std::optional<view::LayerId>& id() const noexcept {
    return id_;
  }
  /// Its stations; null without a layer.
  [[nodiscard]] const StationLayer* stations() const;
  /// The layer's name; empty without one.
  [[nodiscard]] QString layer_name() const;

  [[nodiscard]] std::size_t column() const noexcept { return column_; }
  /// The series shown, as its file has it; null without a layer.
  [[nodiscard]] const core::SeriesMeta* file() const;
  /// The names of the layer's series, with what was stated before: "Water
  /// level".
  [[nodiscard]] QStringList names() const;
  /// `words`, which say what is wrong with series `column`, after its name if
  /// that is not the one shown.
  [[nodiscard]] QString named(std::size_t column, const QString& words) const;
  /// `words` of `error`, likewise; those of the layer as they are.
  [[nodiscard]] QString named(const core::SettingsError& error,
                              const QString& words) const;

 private:
  const ProjectLayerListModel* layers_;
  std::optional<view::LayerId> id_;
  std::size_t column_ = 0;
};

}  // namespace mov::app
