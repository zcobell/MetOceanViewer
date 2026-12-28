// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QAbstractItemModel>
#include <QAbstractListModel>
#include <QModelIndex>

namespace mov::app {

/// Whether `index` is a row of `list`: the first question of its data(). A
/// delegate asks once more, with an invalid index, as its row is removed, so
/// that one is a plain no. Any other index without a row is a mistake, which
/// QAbstractItemModel::checkIndex reports.
[[nodiscard]] inline bool is_row_of(const QAbstractListModel& list,
                                    const QModelIndex& index) {
  using Option = QAbstractItemModel::CheckIndexOption;
  return index.isValid() and
         list.checkIndex(index, Option::IndexIsValid | Option::ParentIsInvalid);
}

}  // namespace mov::app
