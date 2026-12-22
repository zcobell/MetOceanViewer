// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/notification_list_model.hpp"

#include <QAbstractListModel>
#include <QByteArray>
#include <QHash>
#include <QModelIndex>
#include <QObject>
#include <QPointer>
#include <QStringList>
#include <QVariant>
#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <memory>
#include <optional>
#include <utility>

#include "mov/app/toast.hpp"

namespace mov::app {

namespace {

[[nodiscard]] bool is_about(const Toast& toast, const ToastSource* source,
                            RequestGeneration generation) {
  return toast.origin and toast.origin->source.data() == source and
         toast.origin->generation == generation;
}

/// Same kind, title and body: the user would see the same toast twice.
[[nodiscard]] bool looks_the_same(const Toast& a, const Toast& b) {
  return a.kind == b.kind and a.message.title == b.message.title and
         a.message.body == b.message.body;
}

}  // namespace

NotificationListModel::NotificationListModel(TimerSource& timers,
                                             QObject* parent)
    : QAbstractListModel{parent}, timers_{&timers} {}

NotificationListModel::~NotificationListModel() = default;

void NotificationListModel::post(Toast toast) {
  if (toast.origin and not toast.origin->source.isNull()) {
    QObject::connect(toast.origin->source.data(), &ToastSource::withdrawn, this,
                     &NotificationListModel::on_withdrawn,
                     Qt::UniqueConnection);
  }
  if (shown_.size() < max_visible) {
    show(std::move(toast));
    return;
  }
  const auto same = std::ranges::find_if(
      waiting_, [&](const Toast& w) { return looks_the_same(w, toast); });
  if (same != waiting_.end()) {
    *same = std::move(toast);  // the newer origin answers its actions
  } else {
    waiting_.push_back(std::move(toast));
  }
}

std::optional<std::size_t> NotificationListModel::checked_row(
    int row) const noexcept {
  if (row < 0 or static_cast<std::size_t>(row) >= shown_.size()) {
    return std::nullopt;
  }
  return static_cast<std::size_t>(row);
}

void NotificationListModel::dismiss(int row) {
  if (const auto r = checked_row(row)) {
    remove_row(*r);
  }
}

void NotificationListModel::act(int row, int action) {
  const auto r = checked_row(row);
  if (not r) {
    return;
  }
  const std::optional<ToastOrigin>& has_origin = shown_[*r].toast.origin;
  if (not has_origin) {
    return;
  }
  const ToastOrigin& origin = *has_origin;
  if (action < 0 or static_cast<std::size_t>(action) >= origin.actions.size()) {
    return;
  }
  const ActionId id = origin.actions[static_cast<std::size_t>(action)].id;
  const QPointer<ToastSource> source = origin.source;
  const RequestGeneration generation = origin.generation;
  // The toast goes first: the source may post another, or withdraw.
  remove_row(*r);
  if (ToastSource* live = source.data()) {
    live->act(id, generation);
  }
}

int NotificationListModel::rowCount(const QModelIndex& parent) const {
  return parent.isValid() ? 0 : static_cast<int>(shown_.size());
}

QVariant NotificationListModel::data(const QModelIndex& index, int role) const {
  if (not checkIndex(index, CheckIndexOption::IndexIsValid |
                                CheckIndexOption::ParentIsInvalid)) {
    return {};
  }
  const Toast& toast = shown_[static_cast<std::size_t>(index.row())].toast;
  switch (role) {
    case KindRole:
      return QVariant::fromValue(toast.kind);
    case TitleRole:
      return toast.message.title;
    case BodyRole:
      return toast.message.body;
    case DetailsRole:
      return toast.message.details;
    case ActionsRole: {
      QStringList labels;
      if (toast.origin) {
        labels.reserve(static_cast<qsizetype>(toast.origin->actions.size()));
        for (const ToastAction& a : toast.origin->actions) {
          labels.push_back(a.label);
        }
      }
      return labels;
    }
    case ProgressRole:
      if (not toast.progress) {
        return {};
      }
      return toast.progress->total == 0
                 ? 0.0
                 : static_cast<double>(toast.progress->done) /
                       static_cast<double>(toast.progress->total);
    default:
      return {};
  }
}

QHash<int, QByteArray> NotificationListModel::roleNames() const {
  return {{KindRole, "kind"},       {TitleRole, "title"},
          {BodyRole, "body"},       {DetailsRole, "details"},
          {ActionsRole, "actions"}, {ProgressRole, "progress"}};
}

void NotificationListModel::update(Toast toast) {
  assert(toast.origin);
  const ToastSource* const source = toast.origin->source.data();
  const RequestGeneration generation = toast.origin->generation;
  const auto shown = std::ranges::find_if(shown_, [&](const Shown& s) {
    return is_about(s.toast, source, generation);
  });
  if (shown != shown_.end()) {
    shown->toast = std::move(toast);
    shown->expiry = expiry_of(shown->id, shown->toast);
    const QModelIndex at =
        index(static_cast<int>(std::distance(shown_.begin(), shown)));
    Q_EMIT dataChanged(at, at);
    return;
  }
  const auto waiting = std::ranges::find_if(waiting_, [&](const Toast& t) {
    return is_about(t, source, generation);
  });
  if (waiting != waiting_.end()) {
    *waiting = std::move(toast);
    return;
  }
  post(std::move(toast));
}

std::unique_ptr<Timer> NotificationListModel::expiry_of(std::uint64_t id,
                                                        const Toast& toast) {
  if (toast.kind == Toast::Kind::error or toast.progress) {
    return nullptr;
  }
  std::unique_ptr<Timer> expiry =
      timers_->make_timer([this, id] { expire(id); });
  expiry->start(lifetime);
  return expiry;
}

void NotificationListModel::show(Toast toast) {
  const std::uint64_t id = next_id_++;
  std::unique_ptr<Timer> expiry = expiry_of(id, toast);
  const auto row = static_cast<int>(shown_.size());
  beginInsertRows(QModelIndex{}, row, row);
  shown_.push_back(
      Shown{.id = id, .toast = std::move(toast), .expiry = std::move(expiry)});
  endInsertRows();
}

void NotificationListModel::remove_row(std::size_t row) {
  const auto at = static_cast<int>(row);
  beginRemoveRows(QModelIndex{}, at, at);
  // The timer may be the one firing now: Timer allows that.
  shown_.erase(std::next(shown_.begin(), at));
  endRemoveRows();
  promote();
}

void NotificationListModel::expire(std::uint64_t id) {
  const auto it = std::ranges::find(shown_, id, &Shown::id);
  if (it != shown_.end()) {
    remove_row(static_cast<std::size_t>(std::distance(shown_.begin(), it)));
  }
}

void NotificationListModel::on_withdrawn(const ToastSource* source,
                                         RequestGeneration generation) {
  std::erase_if(waiting_, [&](const Toast& t) {
    return is_about(t, source, generation);
  });
  // From the last row up, so the rows still to visit keep their indices.
  // A removal may promote a waiting toast to the end: it is about another
  // request (the matching ones were erased above), and lands past `row`.
  for (std::size_t row = shown_.size(); row-- > 0;) {
    if (is_about(shown_[row].toast, source, generation)) {
      remove_row(row);
    }
  }
}

void NotificationListModel::promote() {
  while (shown_.size() < max_visible and not waiting_.empty()) {
    Toast next = std::move(waiting_.front());
    waiting_.pop_front();
    show(std::move(next));
  }
}

}  // namespace mov::app
