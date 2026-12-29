// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/mark_card.hpp"

#include <QLocale>
#include <QObject>
#include <QString>
#include <algorithm>
#include <cstdint>
#include <iterator>
#include <optional>
#include <utility>
#include <variant>

#include "mov/app/layer_key.hpp"
#include "mov/app/mark_legend.hpp"
#include "mov/app/mark_words.hpp"
#include "mov/app/position_text.hpp"
#include "mov/app/project_layer.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/to_qstring.hpp"
#include "mov/core/hwm.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/core/units.hpp"
#include "mov/view/mark_content.hpp"
#include "mov/view/mark_payload.hpp"
#include "mov/view/mark_ref.hpp"

namespace mov::app {

MarkCard::MarkCard(const ProjectLayerListModel& layers, Selection& selection,
                   QObject* parent)
    : QObject{parent}, layers_{layers}, selection_{selection} {
  QObject::connect(&selection_, &Selection::changed, this, &MarkCard::update);
  QObject::connect(&layers_, &ProjectLayerListModel::layersChanged, this,
                   &MarkCard::update);
  QObject::connect(&layers_, &ProjectLayerListModel::unitsChanged, this,
                   &MarkCard::update);
  update();
}

MarkCard::~MarkCard() = default;

void MarkCard::update() {
  Texts now = texts();
  if (now != texts_) {
    texts_ = std::move(now);
    Q_EMIT changed();
  }
}

MarkCard::Texts MarkCard::texts() const {
  const std::optional<view::MarkRef> ref = selection_.mark();
  if (not ref) {
    return {};
  }
  const MarkLayer* const layer = layers_.marks(*ref);
  if (layer == nullptr) {
    return {};
  }
  const view::MarkContent& content = layer->data()->content;
  const core::HighWaterMark& mark = content.marks[ref->mark];
  const core::HwmCategory category = layer->payload().categories()[ref->mark];
  const QLocale locale;
  const core::LengthUnit unit = core::units_of(layers_.units()).length;
  const auto height = [&](core::Length of) {
    return mark_words::height(locale, of, unit);
  };
  const std::optional<core::Length> error = core::modeled_error(mark);
  const auto* const wet = std::get_if<core::Wet>(&mark.modeled);
  return Texts{
      .active = true,
      .title = QStringLiteral("%1 of %2")
                   .arg(mark_words::name(locale, ref->mark),
                        to_qstring(content.file)),
      .position = position_text(mark.location),
      .mark_class = MarkClass{category},
      .error = error ? mark_words::error(locale, *error, unit) : QString{},
      .range =
          mark_words::range(locale, layer->payload().classes(), category, unit),
      .observed = height(mark.observed),
      .modeled = wet != nullptr ? height(wet->elevation) : QString{},
      .ground = height(mark.ground),
      .depth = height(mark.observed - mark.ground)};
}

void MarkCard::showNext(const LayerKey& layer, const MarkClass& of) {
  const ProjectLayer* const found =
      layer.id() ? layers_.find(*layer.id()) : nullptr;
  const MarkLayer* const marks = found != nullptr ? marks_of(*found) : nullptr;
  if (marks == nullptr) {
    return;
  }
  const auto categories = marks->payload().categories();
  const std::optional<view::MarkRef> selected = selection_.mark();
  const auto from = selected and selected->layer == found->id
                        ? std::next(categories.begin(), selected->mark + 1)
                        : categories.begin();
  const auto after = std::ranges::find(from, categories.end(), of.category());
  const auto next =
      after != categories.end()
          ? after
          : std::ranges::find(categories.begin(), from, of.category());
  // From `from` on, or before it; at `from` itself neither found one.
  if (after == categories.end() and next == from) {
    return;
  }
  selection_.select(view::MarkRef{.layer = found->id,
                                  .mark = static_cast<std::uint32_t>(
                                      next - categories.begin())},
                    Selection::Reveal::fly_to);
}

}  // namespace mov::app
