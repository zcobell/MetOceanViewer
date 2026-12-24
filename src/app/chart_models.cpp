// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/chart_models.hpp"

#include <QAbstractListModel>
#include <QByteArray>
#include <QHash>
#include <QList>
#include <QModelIndex>
#include <QObject>
#include <QVariant>
#include <algorithm>
#include <cassert>
#include <cstddef>
#include <iterator>
#include <optional>
#include <ranges>
#include <span>
#include <type_traits>
#include <utility>
#include <vector>

#include "mov/app/chart_content.hpp"
#include "mov/app/chart_drawing.hpp"
#include "mov/app/chart_readout.hpp"
#include "mov/app/chart_values.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/view/series_display.hpp"

namespace mov::app {

ChartListModel::ChartListModel(QList<QByteArray> roles, QObject* parent)
    : QAbstractListModel{parent}, roles_{std::move(roles)} {}

ChartListModel::~ChartListModel() = default;

void ChartListModel::stage(std::vector<Row> next) {
  // The rows that come or go are one run after the keys both lists begin
  // with; every other row stays, and may have other cells.
  const auto run = static_cast<std::size_t>(
      std::ranges::mismatch(rows_, next, {}, &Row::key, &Row::key).in1 -
      rows_.begin());
  const std::size_t gone = rows_.size() - std::min(rows_.size(), next.size());
  const std::size_t come = next.size() - std::min(rows_.size(), next.size());

  changed_.clear();
  for (std::size_t row = 0; row < next.size(); ++row) {
    if (row >= run and row < run + come) {
      continue;  // a new row
    }
    const std::size_t was = row < run ? row : row - come + gone;
    if (QList<int> roles = changed_roles(rows_[was], next[row]);
        not roles.isEmpty()) {
      changed_.push_back(
          {.row = static_cast<int>(row), .roles = std::move(roles)});
    }
  }
  next_ = std::move(next);

  const auto first = static_cast<int>(run);
  if (come > 0) {
    resize_ = Resize::insert;
    beginInsertRows({}, first, first + static_cast<int>(come) - 1);
  } else if (gone > 0) {
    resize_ = Resize::remove;
    beginRemoveRows({}, first, first + static_cast<int>(gone) - 1);
  }
}

void ChartListModel::commit() noexcept { rows_.swap(next_); }

void ChartListModel::announce() {
  switch (std::exchange(resize_, Resize::none)) {
    case Resize::insert:
      endInsertRows();
      break;
    case Resize::remove:
      endRemoveRows();
      break;
    case Resize::none:
      break;
  }
  for (const CellsChanged& c : std::exchange(changed_, {})) {
    Q_EMIT dataChanged(index(c.row), index(c.row), c.roles);
  }
}

QList<int> ChartListModel::changed_roles(const Row& was, const Row& is) {
  assert(was.cells.size() == is.cells.size());
  QList<int> roles;
  for (std::size_t i = 0; i < is.cells.size(); ++i) {
    if (was.cells[i] != is.cells[i]) {
      roles.push_back(first_role + static_cast<int>(i));
    }
  }
  return roles;
}

int ChartListModel::rowCount(const QModelIndex& parent) const {
  return parent.isValid() ? 0 : static_cast<int>(rows_.size());
}

QVariant ChartListModel::data(const QModelIndex& index, int role) const {
  // Asked by a delegate whose row is being removed; checkIndex would warn.
  if (not index.isValid()) {
    return {};
  }
  if (not checkIndex(index, CheckIndexOption::IndexIsValid |
                                CheckIndexOption::ParentIsInvalid) or
      role < first_role or role >= first_role + roles_.size()) {
    return {};
  }
  return rows_[static_cast<std::size_t>(index.row())]
      .cells[static_cast<std::size_t>(role - first_role)];
}

QHash<int, QByteArray> ChartListModel::roleNames() const {
  QHash<int, QByteArray> names;
  for (int i = 0; i < roles_.size(); ++i) {
    names.insert(first_role + i, roles_[i]);
  }
  return names;
}

TimeTickListModel::TimeTickListModel(QObject* parent)
    : ChartListModel{{"x", "label", "namesDate"}, parent} {}
TimeTickListModel::~TimeTickListModel() = default;

std::vector<ChartListModel::Row> TimeTickListModel::rows(
    std::span<const TimeTickMark> ticks) {
  return core::to_vector(
      ticks | std::views::transform([](const TimeTickMark& t) {
        // Any count is a key; only equality matters.
        return Row{
            .key = static_cast<std::size_t>(t.at.time_since_epoch().count()),
            .cells = {t.x, t.text, t.names_date}};
      }));
}

ValueTickListModel::ValueTickListModel(QObject* parent)
    : ChartListModel{{"y", "label", "zeroLine"}, parent} {}
ValueTickListModel::~ValueTickListModel() = default;

std::vector<ChartListModel::Row> ValueTickListModel::rows(
    std::span<const ValueTickMark> ticks) {
  return core::to_vector(
      ticks | std::views::transform([](const ValueTickMark& t) {
        return Row{.key = 0, .cells = {t.y, t.text, t.zero_line}};
      }));
}

PaneListModel::PaneListModel(QObject* parent)
    : ChartListModel{{"title", "unit", "minValue", "maxValue", "valueTicks",
                      "series", "emptyText"},
                     parent} {}
PaneListModel::~PaneListModel() = default;

std::vector<ChartListModel::Row> PaneListModel::rows(
    std::span<const PaneDrawing> panes, std::span<const ChartSeries> series,
    std::span<ValueTickListModel* const> value_ticks) {
  const auto pane_series = [&](std::size_t index) {
    const ChartSeries& s = series[index];
    const view::SeriesRole role = s.series->role();
    return PaneSeries{.index = static_cast<int>(index),
                      .swatch = swatch_of(s.color),
                      .letter = letter_of(s.color),
                      .observed = role == view::SeriesRole::observed,
                      .predicted = role == view::SeriesRole::predicted};
  };
  return core::to_vector(
      panes | std::views::transform([&](const PaneDrawing& pane) {
        QList<PaneSeries> drawn;
        std::ranges::transform(pane.series, std::back_inserter(drawn),
                               pane_series);
        return Row{
            .key = pane.key,
            .cells = {pane.title, pane.unit, pane.range.min(), pane.range.max(),
                      QVariant::fromValue(value_ticks[pane.key]),
                      QVariant::fromValue(drawn), pane.empty_text}};
      }));
}

ReadoutListModel::ReadoutListModel(QObject* parent)
    : ChartListModel{
          {"label", "swatch", "letter", "predicted", "seriesVisible", "drawn",
           "valueState", "valueText", "dotShown", "dotPane", "dotX", "dotY"},
          parent} {}
ReadoutListModel::~ReadoutListModel() = default;

namespace {

[[nodiscard]] ReadoutListModel::State qml_state(ReadoutState state) {
  switch (state) {
    case ReadoutState::none:
      return ReadoutListModel::None;
    case ReadoutState::value:
      return ReadoutListModel::Value;
    case ReadoutState::missing:
      return ReadoutListModel::Missing;
    case ReadoutState::dry:
      return ReadoutListModel::Dry;
    case ReadoutState::no_sample:
      break;
  }
  return ReadoutListModel::NoSample;
}

}  // namespace

std::vector<ChartListModel::Row> ReadoutListModel::rows(
    std::span<const ReadoutRow> readout) {
  // A row's key is its series: its place.
  return core::to_vector(
      std::views::iota(std::size_t{0}, readout.size()) |
      std::views::transform([readout](std::size_t i) {
        const ReadoutRow& r = readout[i];
        const ReadoutDot dot =
            r.dot.value_or(ReadoutDot{.pane = 0, .x = 0.0, .y = 0.0});
        return Row{
            .key = i,
            .cells = {r.label, r.swatch, r.letter, r.predicted, r.visible,
                      r.drawn, static_cast<int>(qml_state(r.state)), r.text,
                      r.dot.has_value(), static_cast<int>(dot.pane), dot.x,
                      dot.y}};
      }));
}

}  // namespace mov::app
