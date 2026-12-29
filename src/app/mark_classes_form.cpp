// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/mark_classes_form.hpp"

#include <QChar>
#include <QFuture>
#include <QLocale>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QThreadPool>
#include <QtConcurrent/QtConcurrentRun>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <expected>
#include <optional>
#include <ranges>
#include <utility>

#include "mov/app/layer_key.hpp"
#include "mov/app/layer_words.hpp"
#include "mov/app/mark_legend.hpp"
#include "mov/app/message.hpp"
#include "mov/app/notification_list_model.hpp"
#include "mov/app/project_layer.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/settings_store.hpp"
#include "mov/app/to_list.hpp"
#include "mov/app/to_message.hpp"
#include "mov/app/to_qstring.hpp"
#include "mov/app/toast.hpp"
#include "mov/app/typed_number.hpp"
#include "mov/core/hwm.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/units.hpp"
#include "mov/providers/take_finished.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/settings.hpp"

namespace mov::app {

namespace {

/// "−0.5", with the minus sign.
[[nodiscard]] QString break_text(core::Length at, core::MarkUnit unit) {
  const double value = at.as(core::length_unit(unit));
  const QString amount = layer_words::amount(QLocale{}, std::abs(value));
  return value < 0.0 ? QChar{0x2212} + amount : amount;
}

[[nodiscard]] Toast not_classified_toast(fetch::Thrown thrown) {
  return Toast{
      .kind = Toast::Kind::error,
      .message = Message{.title = QStringLiteral("The classes did not change"),
                         .body = thrown_sentence(thrown),
                         .details = {}},
      .origin = {}};
}

}  // namespace

MarkClassesForm::MarkClassesForm(ProjectLayerListModel& layers,
                                 SettingsStore& settings,
                                 NotificationListModel& toasts, QObject* parent)
    : QObject{parent}, layers_{layers}, settings_{settings}, toasts_{toasts} {
  QObject::connect(&layers_, &ProjectLayerListModel::removed, this,
                   [this](view::LayerId id) {
                     wanted_.erase(id);
                     if (edited_ and edited_->layer == id) {
                       close();
                     }
                   });
}

MarkClassesForm::~MarkClassesForm() = default;

void MarkClassesForm::fill(const core::ErrorClasses& classes) {
  fields_ = core::to_vector(
      classes.breaks() | std::views::transform([this](core::Length at) {
        return Field{.text = break_text(at, edited_->unit), .exact = at};
      }));
}

void MarkClassesForm::open(const LayerKey& layer) {
  const ProjectLayer* const found =
      layer.id() ? layers_.find(*layer.id()) : nullptr;
  const MarkLayer* const marks = found != nullptr ? marks_of(*found) : nullptr;
  if (marks == nullptr) {
    return;
  }
  edited_ = Edited{.layer = found->id, .unit = marks->data()->content.unit};
  for_new_layers_ = false;
  const auto wanted = wanted_.find(found->id);
  fill(wanted != wanted_.end() ? wanted->second : marks->payload().classes());
  Q_EMIT changed();
}

void MarkClassesForm::close() {
  edited_.reset();
  fields_.clear();
  for_new_layers_ = false;
  Q_EMIT changed();
}

void MarkClassesForm::setBreak(int index, const QString& text) {
  if (index < 0 or static_cast<std::size_t>(index) >= fields_.size()) {
    return;
  }
  Field& field = fields_[static_cast<std::size_t>(index)];
  if (field.text != text) {
    field = Field{.text = text, .exact = std::nullopt};
    Q_EMIT changed();
  }
}

// QML calls it on an instance.
// NOLINTNEXTLINE(readability-convert-member-functions-to-static)
MarkClass MarkClassesForm::classAt(int index) const {
  const auto found = std::ranges::find(
      core::every_hwm_category, index,
      [](core::HwmCategory category) { return MarkClass{category}.ramp(); });
  return index >= 0 and found != core::every_hwm_category.end()
             ? MarkClass{*found}
             : MarkClass{};
}

void MarkClassesForm::reset() {
  if (edited_) {
    fill(core::ErrorClasses::defaults(edited_->unit));
    Q_EMIT changed();
  }
}

void MarkClassesForm::setForNewLayers(bool wanted) {
  if (for_new_layers_ != wanted) {
    for_new_layers_ = wanted;
    Q_EMIT changed();
  }
}

MarkClassesForm::Entered MarkClassesForm::entered(
    core::MarkUnit file_unit) const {
  core::ErrorClasses::Breaks breaks{};
  const core::LengthUnit unit = core::length_unit(file_unit);
  // A loop: it ends at the first field that is no height.
  for (std::size_t i = 0; i < breaks.size(); ++i) {
    const Field& field = fields_[i];
    const std::optional<double> typed = field.text.trimmed().isEmpty()
                                            ? std::nullopt
                                            : typed_number(field.text);
    // A break beyond any height splits nothing.
    const auto height = typed
                            ? core::checked_elevation(*typed, unit)
                            : std::unexpected{core::ElevationError::not_finite};
    if (not height) {
      const bool too_large =
          height.error() == core::ElevationError::out_of_range;
      return std::unexpected{
          Problem{.at = i,
                  .why = too_large ? QStringLiteral("This is too large.")
                                   : QStringLiteral("Enter a number.")}};
    }
    breaks[i] = field.exact.value_or(*height);
  }
  if (const auto at = core::ErrorClasses::first_not_rising(breaks)) {
    return std::unexpected{Problem{
        .at = *at,
        .why = QStringLiteral("This limit must be above the one before it, %1.")
                   .arg(fields_[*at - 1].text.trimmed())}};
  }
  // They are finite and rise.
  return core::ErrorClasses::make(breaks).value();
}

std::optional<MarkClassesForm::Problem> MarkClassesForm::fault() const {
  if (not edited_) {
    return std::nullopt;
  }
  const Entered classes = entered(edited_->unit);
  return classes ? std::nullopt : std::optional{classes.error()};
}

bool MarkClassesForm::apply() {
  if (not edited_) {
    return false;
  }
  const Entered classes = entered(edited_->unit);
  const ProjectLayer* const layer = layers_.find(edited_->layer);
  const MarkLayer* const marks = layer != nullptr ? marks_of(*layer) : nullptr;
  if (not classes or marks == nullptr) {
    return false;
  }
  if (for_new_layers_) {
    settings_.update([&](view::UserSettings& settings) {
      settings.preferences.mark_classes.set(edited_->unit, *classes);
    });
  }
  classify(*marks, *classes);
  return true;
}

void MarkClassesForm::classify(const MarkLayer& layer,
                               const core::ErrorClasses& classes) {
  const view::LayerId id = layer.id();
  if (not wanted_.contains(id) and layer.payload().classes() == classes) {
    return;
  }
  wanted_.insert_or_assign(id, classes);
  // Nothing may follow the then(): the pool may be done already, and it then
  // runs here.
  QtConcurrent::run(QThreadPool::globalInstance(), [layer, classes]() noexcept {
    return layer.classified(classes);
  }).then(this, [this, id, classes](QFuture<MarkLayer::Build> made) {
    on_classified(id, classes, providers::take_finished(made));
  });
}

void MarkClassesForm::on_classified(view::LayerId layer,
                                    core::ErrorClasses classes,
                                    MarkLayer::Build made) {
  const auto wanted = wanted_.find(layer);
  if (wanted == wanted_.end() or wanted->second != classes) {
    return;  // the layer is gone, or has been given others since
  }
  wanted_.erase(wanted);
  if (made) {
    layers_.set_marks(*std::move(made));
  } else {
    toasts_.post(not_classified_toast(made.error()));
  }
}

QString MarkClassesForm::layerName() const {
  const ProjectLayer* const layer =
      edited_ ? layers_.find(edited_->layer) : nullptr;
  return layer != nullptr ? layer->name : QString{};
}

QStringList MarkClassesForm::breaks() const {
  return to_list(fields_ | std::views::transform(&Field::text));
}

QString MarkClassesForm::unit() const {
  return edited_ ? to_qstring(core::symbol(core::length_unit(edited_->unit)))
                 : QString{};
}

int MarkClassesForm::problemAt() const {
  return fault()
      .transform([](const Problem& p) { return static_cast<int>(p.at); })
      .value_or(-1);
}

QString MarkClassesForm::problem() const {
  return fault()
      .transform([](const Problem& p) { return p.why; })
      .value_or(QString{});
}

}  // namespace mov::app
