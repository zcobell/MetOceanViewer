// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/hwm_classes_form.hpp"

#include <QFuture>
#include <QObject>
#include <QString>
#include <QThreadPool>
#include <QtConcurrent/QtConcurrentRun>
#include <optional>
#include <utility>

#include "mov/app/hwm_breaks.hpp"
#include "mov/app/layer_key.hpp"
#include "mov/app/message.hpp"
#include "mov/app/notification_list_model.hpp"
#include "mov/app/project_layer.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/settings_store.hpp"
#include "mov/app/to_message.hpp"
#include "mov/app/toast.hpp"
#include "mov/core/hwm.hpp"
#include "mov/core/shared.hpp"
#include "mov/providers/take_finished.hpp"
#include "mov/view/class_limits.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/settings.hpp"

namespace mov::app {

namespace {

[[nodiscard]] Toast not_classified_toast(fetch::Thrown thrown) {
  return Toast{
      .kind = Toast::Kind::error,
      .message = Message{.title = QStringLiteral("The classes did not change"),
                         .body = thrown_sentence(thrown),
                         .details = {}},
      .origin = {}};
}

}  // namespace

HwmClassesForm::HwmClassesForm(ProjectLayerListModel& layers,
                               SettingsStore& settings,
                               NotificationListModel& toasts, Sort sort,
                               QObject* parent)
    : QObject{parent},
      layers_{layers},
      settings_{settings},
      toasts_{toasts},
      sort_{sort} {
  QObject::connect(this, &HwmClassesForm::changed, this,
                   &HwmClassesForm::canApplyChanged);
  QObject::connect(&limits_, &HwmBreaks::changed, this,
                   &HwmClassesForm::canApplyChanged);
  QObject::connect(&layers_, &ProjectLayerListModel::removed, this,
                   [this](view::LayerId id) {
                     if (edited_ == id) {
                       close();
                     }
                   });
  QObject::connect(&layers_, &ProjectLayerListModel::replaced, this,
                   [this] { close(); });
}

HwmClassesForm::~HwmClassesForm() = default;

void HwmClassesForm::open(const LayerKey& layer) {
  const HwmLayer* const marks = layers_.marks(layer);
  if (marks == nullptr) {
    return;
  }
  edited_ = marks->id();
  for_new_layers_ = false;
  limits_.show(view::limits_of(marks->classes(), marks->data()->content.unit));
  Q_EMIT changed();
}

void HwmClassesForm::close() {
  edited_.reset();
  limits_.show(std::nullopt);
  for_new_layers_ = false;
  Q_EMIT changed();
}

void HwmClassesForm::setForNewLayers(bool wanted) {
  if (for_new_layers_ != wanted) {
    for_new_layers_ = wanted;
    Q_EMIT changed();
  }
}

bool HwmClassesForm::canApply() const { return edited_ and limits_.classes(); }

bool HwmClassesForm::apply() {
  const HwmLayer* const marks =
      edited_ ? layers_.marks(LayerKey{*edited_}) : nullptr;
  const std::optional<core::ErrorClasses> classes = limits_.classes();
  if (marks == nullptr or not classes) {
    return false;
  }
  const core::MarkUnit unit = marks->data()->content.unit;
  const bool for_new_layers = for_new_layers_;
  // Last, and of values alone: both tell, and whoever hears of it can take the
  // layer away, or this form's edit.
  classify(*marks, *classes);
  if (for_new_layers) {
    settings_.update([&](view::UserSettings& settings) {
      settings.preferences.hwm_classes.set(unit, *classes);
    });
  }
  return true;
}

void HwmClassesForm::classify(const HwmLayer& layer,
                              const core::ErrorClasses& classes) {
  if (layer.classes() == classes) {
    return;
  }
  const core::Shared<HwmData>& marks = layer.data();
  layers_.set_classes(marks->id, classes);
  if (layer.payload().classes() == classes) {
    return;  // back to what is shown, before the ones between were sorted
  }
  // Nothing may follow the then(): the pool may be done already, and it then
  // runs here. An answer that is late, for a layer that is gone or has been
  // given others since, changes nothing.
  QtConcurrent::run(QThreadPool::globalInstance(), [sort = sort_, marks,
                                                    classes]() noexcept {
    return sort(*marks, classes);
  }).then(this, [this, id = marks->id, classes](QFuture<HwmSorted> done) {
    const HwmSorted sorted = providers::take_finished(done);
    if (sorted) {
      layers_.set_payload(*sorted);
    } else if (layers_.give_up_classes(id, classes)) {
      toasts_.post(not_classified_toast(sorted.error()));
    }
  });
}

QString HwmClassesForm::layerName() const {
  const ProjectLayer* const layer = edited_ ? layers_.find(*edited_) : nullptr;
  return layer != nullptr ? layer->name : QString{};
}

}  // namespace mov::app
