// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <cstdint>
#include <map>
#include <optional>
#include <span>

#include "mov/app/session_install.hpp"
#include "mov/io/session.hpp"
#include "mov/view/layer_id.hpp"

namespace mov::app {

class NotificationListModel;
class ProjectLayerListModel;

/// Tells the user in a toast when a layer is added that no session can hold,
/// and when the layers have become too many for one: then, and not first at a
/// save. Each layer is weighed once, on the pool.
///
/// GUI thread.
class SessionRoom : public QObject {
  Q_OBJECT

 public:
  /// `largest` is what the layers may take together
  /// (io::session_limits::memory_bytes). Both others must outlive this.
  SessionRoom(const ProjectLayerListModel& layers,
              NotificationListModel& toasts, std::uint64_t largest,
              QObject* parent = nullptr);

  /// The layers will be those of `shares`, which were weighed when they were
  /// built.
  void expect(std::span<const LayerShare> shares);

 private:
  /// Finds out what each new layer takes in a file.
  void weigh();
  void on_weighed(std::span<const LayerShare> shares);
  /// Tells, once, when the layers have become too many for one.
  void check();

  const ProjectLayerListModel& layers_;
  NotificationListModel& toasts_;
  std::uint64_t largest_;
  /// What each layer takes in a file; nullopt while that is found out, and for
  /// one that no session can hold.
  std::map<view::LayerId, std::optional<io::SessionShare>> shares_;
  bool told_ = false;
};

}  // namespace mov::app
