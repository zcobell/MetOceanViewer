// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// A toast and who answers its actions (docs/gui-design.md §4.6). Toasts are
// for background events and for actions the user started elsewhere (S9);
// a selection fetch never raises one. NotificationListModel shows them.

#include <QObject>
#include <QPointer>
#include <QString>
#include <QtCore/QtTypes>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "mov/app/message.hpp"

namespace mov::app {

/// Which of a source's actions the user chose. Each source names its own.
struct ActionId {
  std::uint32_t value;
  friend constexpr auto operator<=>(ActionId, ActionId) = default;
};

/// The generation of a source's request that a toast is about: the source
/// counts its requests, and a toast about a superseded one is stale.
struct RequestGeneration {
  std::uint64_t value;
  friend constexpr auto operator<=>(RequestGeneration,
                                    RequestGeneration) = default;
};

/// Who answers a toast's actions and may take its toasts back: a
/// view-model that posts toasts about its requests. It checks the
/// generation before acting, and withdraws the toasts of a request it has
/// superseded.
class ToastSource : public QObject {
  Q_OBJECT

 public:
  using QObject::QObject;
  ToastSource(const ToastSource&) = delete;
  ToastSource& operator=(const ToastSource&) = delete;
  ToastSource(ToastSource&&) = delete;
  ToastSource& operator=(ToastSource&&) = delete;
  ~ToastSource() override = default;

  /// The user chose action `id` of a toast about request `generation`;
  /// the toast is gone already.
  virtual void act(ActionId id, RequestGeneration generation) = 0;

  /// Takes back every toast of this source about request `generation`,
  /// shown or waiting.
  void withdraw(RequestGeneration generation) {
    Q_EMIT withdrawn(this, generation);
  }

 Q_SIGNALS:
  void withdrawn(mov::app::ToastSource* source,
                 mov::app::RequestGeneration generation);
};

/// A button on a toast: its label and the action it names to the source.
struct ToastAction {
  QString label;
  ActionId id;
};

/// Where a toast comes from: the source and the request it is about, and
/// the actions the source answers. A source that is gone by the time the
/// user chooses an action makes it do nothing but close the toast.
struct ToastOrigin {
  QPointer<ToastSource> source;
  RequestGeneration generation;
  std::vector<ToastAction> actions;
};

/// How far some work has come: `done` of `total`, which is not 0.
struct ToastProgress {
  std::size_t done;
  std::size_t total;
  friend constexpr bool operator==(ToastProgress, ToastProgress) = default;
};

/// The work under way that a toast is about.
struct ToastWork {
  /// None for work that cannot say how far it is: the toast has no bar.
  std::optional<ToastProgress> progress = std::nullopt;
  friend constexpr bool operator==(const ToastWork&,
                                   const ToastWork&) = default;
};

/// One notification.
struct Toast {
  Q_GADGET

 public:
  /// The house Toast's Kind (src/ui/qml/design/Toast.qml) mirrors this
  /// order; tests/ui/test_toast.cpp pins it.
  enum class Kind : quint8 { info, success, warning, error };
  Q_ENUM(Kind)

  /// An error stays until dismissed; the others leave on their own.
  Kind kind;
  Message message;
  /// None for a toast no source answers or withdraws (the settings
  /// toasts); a toast with an origin may have no actions and still be
  /// withdrawn.
  std::optional<ToastOrigin> origin;
  /// Work under way: the toast stays until its source updates
  /// it (NotificationListModel::update) or withdraws it. None for the
  /// rest.
  std::optional<ToastWork> work = std::nullopt;
};

}  // namespace mov::app
