// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/hwm_card.hpp"

#include <QLocale>
#include <QObject>
#include <QString>
#include <optional>
#include <utility>
#include <variant>

#include "mov/app/hwm_legend.hpp"
#include "mov/app/hwm_words.hpp"
#include "mov/app/plain_line.hpp"
#include "mov/app/position_text.hpp"
#include "mov/app/project_layer.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/selection.hpp"
#include "mov/core/hwm.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/core/units.hpp"
#include "mov/view/hwm_ref.hpp"

namespace mov::app {

HwmCard::HwmCard(const ProjectLayerListModel& layers,
                 const Selection& selection, QObject* parent)
    : QObject{parent}, layers_{layers}, selection_{selection} {
  QObject::connect(&selection_, &Selection::changed, this, &HwmCard::update);
  QObject::connect(&layers_, &ProjectLayerListModel::layersChanged, this,
                   &HwmCard::update);
  QObject::connect(&layers_, &ProjectLayerListModel::unitsChanged, this,
                   &HwmCard::update);
  update();
}

HwmCard::~HwmCard() = default;

void HwmCard::update() {
  Texts now = texts();
  if (now != texts_) {
    texts_ = std::move(now);
    Q_EMIT changed();
  }
}

HwmCard::Texts HwmCard::texts() const {
  const std::optional<view::HwmRef> ref = selection_.mark();
  const std::optional<HwmAt> found = ref ? layers_.mark(*ref) : std::nullopt;
  if (not found) {
    return {};
  }
  const core::HighWaterMark& mark = *found->mark;
  const QLocale locale;
  const core::LengthUnit unit = core::units_of(layers_.units()).length;
  const auto height = [&](core::Length at) {
    return hwm_words::height(locale, at, unit);
  };
  const std::optional<core::Length> error = core::modeled_error(mark);
  const auto* const wet = std::get_if<core::Wet>(&mark.modeled);
  return Texts{
      .active = true,
      .title = QStringLiteral("%1 of %2")
                   .arg(hwm_words::name(locale, ref->mark),
                        plain_line(found->layer->data()->content.file)),
      .position = position_text(mark.location),
      .hwm_class = HwmClass{found->category},
      .error = error ? hwm_words::error(locale, *error, unit) : QString{},
      .range = hwm_words::range(locale, found->layer->payload().classes(),
                                found->category, unit),
      .observed = height(mark.observed),
      .modeled = wet != nullptr ? height(wet->elevation) : QString{},
      .ground = height(mark.ground),
      .depth = hwm_words::depth(locale, mark, unit)};
}

}  // namespace mov::app
