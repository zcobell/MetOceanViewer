// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/mark_walk.hpp"

#include <QObject>
#include <cstdint>
#include <optional>

#include "mov/app/layer_key.hpp"
#include "mov/app/mark_legend.hpp"
#include "mov/app/project_layer.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/selection.hpp"
#include "mov/view/mark_payload.hpp"
#include "mov/view/mark_ref.hpp"

namespace mov::app {

MarkWalk::MarkWalk(const ProjectLayerListModel& layers, Selection& selection,
                   QObject* parent)
    : QObject{parent}, layers_{layers}, selection_{selection} {}

MarkWalk::~MarkWalk() = default;

void MarkWalk::showNext(const LayerKey& layer, const MarkClass& markClass) {
  const MarkLayer* const marks = layers_.marks(layer);
  if (marks == nullptr) {
    return;
  }
  const std::optional<view::MarkRef> selected = selection_.mark();
  const std::optional<std::uint32_t> after =
      selected and selected->layer == marks->id()
          ? std::optional{selected->mark}
          : std::nullopt;
  if (const auto next = view::next_mark(marks->payload().categories(),
                                        markClass.category(), after)) {
    selection_.select(view::MarkRef{.layer = marks->id(), .mark = *next},
                      Selection::Reveal::fly_to);
  }
}

}  // namespace mov::app
