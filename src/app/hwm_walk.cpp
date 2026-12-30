// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/hwm_walk.hpp"

#include <QObject>
#include <cstdint>
#include <optional>

#include "mov/app/hwm_legend.hpp"
#include "mov/app/layer_key.hpp"
#include "mov/app/project_layer.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/selection.hpp"
#include "mov/view/hwm_payload.hpp"
#include "mov/view/hwm_ref.hpp"

namespace mov::app {

HwmWalk::HwmWalk(const ProjectLayerListModel& layers, Selection& selection,
                 QObject* parent)
    : QObject{parent}, layers_{layers}, selection_{selection} {}

HwmWalk::~HwmWalk() = default;

void HwmWalk::showNext(const LayerKey& layer, const HwmClass& hwmClass) {
  const HwmLayer* const marks = layers_.marks(layer);
  if (marks == nullptr) {
    return;
  }
  const std::optional<view::HwmRef> selected = selection_.mark();
  const std::optional<std::uint32_t> after =
      selected and selected->layer == marks->id()
          ? std::optional{selected->mark}
          : std::nullopt;
  if (const auto next = view::next_mark(marks->payload().categories(),
                                        hwmClass.category(), after)) {
    selection_.select(view::HwmRef{.layer = marks->id(), .mark = *next},
                      Selection::Reveal::fly_to);
  }
}

}  // namespace mov::app
