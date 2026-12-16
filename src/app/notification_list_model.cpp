// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/notification_list_model.hpp"

#include <QAbstractListModel>
#include <QByteArray>
#include <QHash>
#include <QModelIndex>
#include <QObject>
#include <QStringList>
#include <QVariant>
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <memory>
#include <utility>

#include "mov/app/toast.hpp"

namespace mov::app {

namespace {

[[nodiscard]] bool is_about(const Toast& toast, const QObject* source,
                            std::uint64_t token) {
  return std::ranges::any_of(toast.actions, [&](const ToastAction& a) {
    return a.source.data() == source and a.token == token;
  });
}

}  // namespace

NotificationListModel::NotificationListModel(TimerSource& timers,
                                             QObject* parent)
    : QAbstractListModel{parent}, timers_{&timers} {}

NotificationListModel::~NotificationListModel() = default;

void NotificationListModel::post(Toast toast) {
  for (const ToastAction& action : toast.actions) {
    if (not action.source.isNull()) {
      QObject::connect(action.source.data(), &ToastSource::withdrawn, this,
                       &NotificationListModel::on_withdrawn,
                       Qt::UniqueConnection);
    }
  }
  if (shown_.size() < max_visible) {
    show(std::move(toast));
  } else {
    waiting_.push_back(std::move(toast));
  }
}

void NotificationListModel::dismiss(int row) {
  if (row < 0 or static_cast<std::size_t>(row) >= shown_.size()) {
    return;
  }
  remove_row(static_cast<std::size_t>(row));
}

void NotificationListModel::act(int row, int action) {
  if (row < 0 or static_cast<std::size_t>(row) >= shown_.size()) {
    return;
  }
  const auto& actions = shown_[static_cast<std::size_t>(row)].toast.actions;
  if (action < 0 or static_cast<std::size_t>(action) >= actions.size()) {
    return;
  }
  const ToastAction chosen = actions[static_cast<std::size_t>(action)];
  // The toast goes first: the source may post another, or withdraw.
  remove_row(static_cast<std::size_t>(row));
  if (ToastSource* source = chosen.source.data()) {
    source->act(chosen.id, chosen.token);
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
      labels.reserve(static_cast<qsizetype>(toast.actions.size()));
      for (const ToastAction& a : toast.actions) {
        labels.push_back(a.label);
      }
      return labels;
    }
    default:
      return {};
  }
}

QHash<int, QByteArray> NotificationListModel::roleNames() const {
  return {{KindRole, "kind"},
          {TitleRole, "title"},
          {BodyRole, "body"},
          {DetailsRole, "details"},
          {ActionsRole, "actions"}};
}

void NotificationListModel::show(Toast toast) {
  const std::uint64_t id = next_id_++;
  std::unique_ptr<Timer> expiry;
  if (toast.kind != Toast::Kind::error) {
    expiry = timers_->make_timer([this, id] { expire(id); });
    expiry->start(lifetime);
  }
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

void NotificationListModel::on_withdrawn(std::uint64_t token) {
  const QObject* source = sender();
  std::erase_if(waiting_,
                [&](const Toast& t) { return is_about(t, source, token); });
  // From the last row up, so the rows above keep their indices; each
  // removal may promote a waiting toast, which is about another request.
  for (std::size_t row = shown_.size(); row-- > 0;) {
    if (row < shown_.size() and is_about(shown_[row].toast, source, token)) {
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
