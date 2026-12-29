// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/mark_classes_form.hpp"

#include <QFuture>
#include <QObject>
#include <QString>
#include <QThreadPool>
#include <QtConcurrent/QtConcurrentRun>
#include <optional>
#include <utility>

#include "mov/app/layer_key.hpp"
#include "mov/app/mark_breaks.hpp"
#include "mov/app/message.hpp"
#include "mov/app/notification_list_model.hpp"
#include "mov/app/project_layer.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/settings_store.hpp"
#include "mov/app/to_message.hpp"
#include "mov/app/toast.hpp"
#include "mov/core/hwm.hpp"
#include "mov/providers/take_finished.hpp"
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

MarkClassesForm::MarkClassesForm(ProjectLayerListModel& layers,
                                 SettingsStore& settings,
                                 NotificationListModel& toasts, QObject* parent)
    : QObject{parent}, layers_{layers}, settings_{settings}, toasts_{toasts} {
  QObject::connect(&layers_, &ProjectLayerListModel::removed, this,
                   [this](view::LayerId id) {
                     wanted_.erase(id);
                     if (edited_ == id) {
                       close();
                     }
                   });
}

MarkClassesForm::~MarkClassesForm() = default;

void MarkClassesForm::open(const LayerKey& layer) {
  const ProjectLayer* const found =
      layer.id() ? layers_.find(*layer.id()) : nullptr;
  const MarkLayer* const marks = found != nullptr ? marks_of(*found) : nullptr;
  if (marks == nullptr) {
    return;
  }
  edited_ = found->id;
  for_new_layers_ = false;
  const auto wanted = wanted_.find(found->id);
  limits_.fill(
      wanted != wanted_.end() ? wanted->second : marks->payload().classes(),
      marks->data()->content.unit);
  Q_EMIT changed();
}

void MarkClassesForm::close() {
  edited_.reset();
  limits_.clear();
  for_new_layers_ = false;
  Q_EMIT changed();
}

void MarkClassesForm::setForNewLayers(bool wanted) {
  if (for_new_layers_ != wanted) {
    for_new_layers_ = wanted;
    Q_EMIT changed();
  }
}

bool MarkClassesForm::apply() {
  if (not edited_) {
    return false;
  }
  const std::optional<core::ErrorClasses> classes = limits_.classes();
  const ProjectLayer* const layer = layers_.find(*edited_);
  const MarkLayer* const marks = layer != nullptr ? marks_of(*layer) : nullptr;
  if (not classes or marks == nullptr) {
    return false;
  }
  if (for_new_layers_) {
    settings_.update([&](view::UserSettings& settings) {
      settings.preferences.mark_classes.set(marks->data()->content.unit,
                                            *classes);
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
      edited_ ? layers_.find(*edited_) : nullptr;
  return layer != nullptr ? layer->name : QString{};
}

}  // namespace mov::app
