// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <optional>

#include "mov/view/layer_id.hpp"

namespace mov::app {

/// A project layer's id (view::LayerId) on its way through QML, which only
/// passes it on: from the layer's row to a dialog, and back to C++. QML's name
/// is `layerKey`. Unlike a row it still names the layer when others go.
class LayerKey {
  Q_GADGET

 public:
  /// None: no layer has it.
  constexpr LayerKey() noexcept = default;
  // Implicit: it is the same id.
  constexpr LayerKey(view::LayerId id) noexcept : id_{id} {}

  [[nodiscard]] constexpr const std::optional<view::LayerId>& id()
      const noexcept {
    return id_;
  }

  friend constexpr bool operator==(const LayerKey&, const LayerKey&) = default;

 private:
  std::optional<view::LayerId> id_;
};

}  // namespace mov::app
