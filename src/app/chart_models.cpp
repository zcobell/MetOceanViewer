// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/chart_models.hpp"

namespace mov::app {

ChartListModel::ChartListModel(QList<QByteArray> roles, QObject* parent)
    : QAbstractListModel{parent}, roles_{std::move(roles)} {}
ChartListModel::~ChartListModel() = default;
void ChartListModel::stage(std::vector<Row>) {}
void ChartListModel::commit() noexcept {}
void ChartListModel::announce() {}
int ChartListModel::rowCount(const QModelIndex&) const { return 0; }
QVariant ChartListModel::data(const QModelIndex&, int) const { return {}; }
QHash<int, QByteArray> ChartListModel::roleNames() const { return {}; }
TimeTickListModel::TimeTickListModel(QObject* p) : ChartListModel{{}, p} {}
TimeTickListModel::~TimeTickListModel() = default;
ValueTickListModel::ValueTickListModel(QObject* p) : ChartListModel{{}, p} {}
ValueTickListModel::~ValueTickListModel() = default;
PaneListModel::PaneListModel(QObject* p) : ChartListModel{{}, p} {}
PaneListModel::~PaneListModel() = default;
ReadoutListModel::ReadoutListModel(QObject* p) : ChartListModel{{}, p} {}
ReadoutListModel::~ReadoutListModel() = default;

}  // namespace mov::app
