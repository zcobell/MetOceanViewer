// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// A toast and who answers its actions (docs/gui-design.md §4.6). Toasts are
// for background events and for actions the user started elsewhere (S9);
// a selection fetch never raises one. NotificationListModel shows them.

#include <QObject>
#include <QPointer>
#include <QString>
#include <compare>
#include <cstdint>
#include <vector>

#include "mov/app/message.hpp"

namespace mov::app {

/// Which of a source's actions the user chose. Each source names its own.
struct ActionId {
  std::uint32_t value;
  friend constexpr auto operator<=>(ActionId, ActionId) = default;
};

/// Who answers a toast's actions: a view-model that posted toasts about
/// its requests. Each toast carries a token, the generation of the request
/// it is about; the source checks it before acting, and withdraws the
/// toasts of a request it has superseded.
class ToastSource : public QObject {
  Q_OBJECT

 public:
  using QObject::QObject;
  ToastSource(const ToastSource&) = delete;
  ToastSource& operator=(const ToastSource&) = delete;
  ToastSource(ToastSource&&) = delete;
  ToastSource& operator=(ToastSource&&) = delete;
  ~ToastSource() override = default;

  /// The user chose action `id` of a toast about request `token`; the
  /// toast is gone already.
  virtual void act(ActionId id, std::uint64_t token) = 0;

  /// Takes back every toast of this source about request `token`, shown
  /// or waiting.
  void withdraw(std::uint64_t token) { Q_EMIT withdrawn(token); }

 Q_SIGNALS:
  void withdrawn(std::uint64_t token);
};

/// A button on a toast. A source that is gone by the time the user
/// chooses it makes it do nothing but close the toast.
struct ToastAction {
  QString label;
  QPointer<ToastSource> source;
  ActionId id;
  /// The generation of the request the toast is about.
  std::uint64_t token;
};

/// One notification.
struct Toast {
  Q_GADGET

 public:
  enum class Kind : std::uint8_t { info, success, warning, error };
  Q_ENUM(Kind)

  /// An error stays until dismissed; the others leave on their own.
  Kind kind;
  Message message;
  std::vector<ToastAction> actions;
};

}  // namespace mov::app
