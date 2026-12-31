// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/pair_picker.hpp"

#include <QByteArray>
#include <QHash>
#include <QLocale>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <algorithm>
#include <cstddef>
#include <iterator>
#include <optional>
#include <utility>
#include <variant>
#include <vector>

#include "mov/app/comparison_words.hpp"
#include "mov/app/list_row.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/run_pairs.hpp"
#include "mov/app/station_facts.hpp"
#include "mov/app/to_qstring.hpp"
#include "mov/app/typed_number.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/quantity.hpp"
#include "mov/view/observed_choice.hpp"
#include "mov/view/pairing.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::app {

namespace {

[[nodiscard]] const view::Paired* paired(
    const std::optional<view::Pairing>& pairing) {
  return pairing ? std::get_if<view::Paired>(&*pairing) : nullptr;
}

/// Whether `candidate` is what the pair is now.
[[nodiscard]] bool is_partner(const std::optional<view::Pairing>& pairing,
                              const view::StationRef& candidate) {
  const view::Paired* const with = paired(pairing);
  return with != nullptr and with->station == candidate;
}

}  // namespace

PairPicker::PairPicker(RunPairs& pairs, StationSources stations,
                       QObject* parent)
    : QAbstractListModel{parent}, pairs_{&pairs}, sources_{stations} {
  QObject::connect(pairs_, &RunPairs::changed, this, &PairPicker::refresh);
  QObject::connect(&sources_.projects, &ProjectLayerListModel::layersChanged,
                   this, &PairPicker::refresh);
  refresh();
}

PairPicker::~PairPicker() = default;

void PairPicker::set_runs(std::vector<Run> runs,
                          std::optional<core::QuantityId> quantity) {
  if (runs == runs_ and quantity == quantity_) {
    return;
  }
  runs_ = std::move(runs);
  quantity_ = std::move(quantity);
  const bool stays =
      chosen_ and std::ranges::contains(runs_, *chosen_, &Run::station);
  if (not stays) {
    chosen_ =
        runs_.empty() ? std::nullopt : std::optional{runs_.front().station};
  }
  refresh();
}

void PairPicker::refresh() {
  std::vector<Row> rows = rows_now();
  if (rows.size() != rows_.size()) {
    beginResetModel();
    rows_ = std::move(rows);
    endResetModel();
  } else if (rows != rows_) {
    // The rows stay, and with them the focus.
    rows_ = std::move(rows);
    Q_EMIT dataChanged(index(0), index(static_cast<int>(rows_.size()) - 1));
  }
  if (Told now = told_now(); told_ != now) {
    told_ = std::move(now);
    Q_EMIT changed();
  }
}

PairPicker::Told PairPicker::told_now() const {
  return {.runs = runs_,
          .run = chosen_,
          .chosen = chosen(),
          .tolerance = tolerance(),
          .tide_offered = tideOffered(),
          .against_tide = againstTide()};
}

const PairPicker::Run* PairPicker::chosen_run() const {
  const auto found =
      chosen_ ? std::ranges::find(runs_, *chosen_, &Run::station) : runs_.end();
  return found != runs_.end() ? &*found : nullptr;
}

std::vector<view::Nearby> PairPicker::stations(
    const Run& run, const core::QuantityId& quantity) const {
  const view::PairingInputs& inputs = pairs_->inputs();
  std::vector<view::Nearby> found =
      view::within_reach(inputs, run.station, quantity);
  if (found.empty()) {
    if (auto beyond = view::nearest_beyond(inputs, run.station, quantity)) {
      found.push_back(*std::move(beyond));
    }
  }
  const auto pairing = view::pairing_of(inputs, run.station, quantity);
  const view::Paired* const with = paired(pairing);
  if (with != nullptr and
      not std::ranges::contains(found, with->station, &view::Nearby::station)) {
    found.push_back({.station = with->station,
                     .distance = with->distance,
                     .as = with->by,
                     .on = std::nullopt});
  }
  return found;
}

PairPicker::Row PairPicker::row_of(
    const view::Nearby& station,
    const std::optional<view::Pairing>& pairing) const {
  const QLocale locale;
  const StationFacts facts = facts_of(sources_, station.station);
  QStringList detail{comparison_words::distance(locale, station.distance),
                     facts.label};
  if (station.on) {
    detail << QStringLiteral("has %1").arg(
        to_qstring(core::to_string(station.on->value())));
  }
  if (std::holds_alternative<view::NotThen>(station.as)) {
    detail << QStringLiteral("no data at the run's time");
  }
  return {.station = station.station,
          .label = facts.name,
          .detail = detail.join(QStringLiteral(" · ")),
          .chosen = is_partner(pairing, station.station)};
}

std::vector<PairPicker::Row> PairPicker::rows_now() const {
  const Run* const run = chosen_run();
  if (run == nullptr or not quantity_) {
    return {};
  }
  const auto pairing =
      view::pairing_of(pairs_->inputs(), run->station, *quantity_);
  std::vector<Row> rows;
  std::ranges::transform(
      stations(*run, *quantity_), std::back_inserter(rows),
      [&](const view::Nearby& station) { return row_of(station, pairing); });
  rows.push_back(
      {.station = std::nullopt,
       .label = QStringLiteral("None"),
       .detail = QStringLiteral("Compare it with no gauge"),
       .chosen =
           pairing and std::holds_alternative<view::UnpairedByUser>(*pairing)});
  return rows;
}

void PairPicker::choose(int row) {
  const Run* const run = chosen_run();
  if (run == nullptr or not quantity_ or row < 0 or
      std::cmp_greater_equal(row, rows_.size())) {
    return;
  }
  // By value: the pairs' signal makes other rows.
  const view::ProjectStationRef station = run->station;
  const std::optional<view::StationRef> with =
      rows_[static_cast<std::size_t>(row)].station;
  if (with and
      is_partner(view::pairing_by_rule(pairs_->inputs(), station, *quantity_),
                 *with)) {
    pairs_->pair_by_rule(station);
  } else {
    pairs_->pair_with(station, with);
  }
}

QStringList PairPicker::runNames() const {
  QStringList names;
  std::ranges::transform(runs_, std::back_inserter(names), &Run::name);
  return names;
}

int PairPicker::run() const noexcept {
  const auto found =
      chosen_ ? std::ranges::find(runs_, *chosen_, &Run::station) : runs_.end();
  return found != runs_.end() ? static_cast<int>(found - runs_.begin()) : -1;
}

void PairPicker::setRun(int run) {
  if (run < 0 or std::cmp_greater_equal(run, runs_.size())) {
    return;
  }
  chosen_ = runs_[static_cast<std::size_t>(run)].station;
  refresh();
}

int PairPicker::chosen() const noexcept {
  const auto row = std::ranges::find(rows_, true, &Row::chosen);
  return row != rows_.end() ? static_cast<int>(row - rows_.begin()) : -1;
}

int PairPicker::tolerance() const { return pairs_->tolerance().meters(); }

void PairPicker::typeTolerance(const QString& meters) {
  if (const auto tolerance = typed_tolerance(meters)) {
    pairs_->set_tolerance(*tolerance);
  }
}

bool PairPicker::tideOffered() const {
  return quantity_ == core::QuantityId{core::Quantity::water_level} and
         chosen_run() != nullptr;
}

bool PairPicker::againstTide() const {
  const Run* const run = chosen_run();
  return run != nullptr and
         pairs_->inputs().against_tide.contains(run->station.layer);
}

void PairPicker::setAgainstTide(bool tide) {
  if (const Run* const run = chosen_run()) {
    pairs_->compare_with(run->station.layer,
                         tide ? Against::predicted_tide : Against::measured);
  }
}

int PairPicker::rowCount(const QModelIndex& parent) const {
  return parent.isValid() ? 0 : static_cast<int>(rows_.size());
}

QVariant PairPicker::data(const QModelIndex& index, int role) const {
  if (not is_row_of(*this, index)) {
    return {};
  }
  const Row& row = rows_[static_cast<std::size_t>(index.row())];
  switch (role) {
    case LabelRole:
      return row.label;
    case DetailRole:
      return row.detail;
    case ChosenRole:
      return row.chosen;
    case NoneRole:
      return not row.station.has_value();
    default:
      return {};
  }
}

QHash<int, QByteArray> PairPicker::roleNames() const {
  return {{LabelRole, "label"},
          {DetailRole, "detail"},
          {ChosenRole, "chosen"},
          {NoneRole, "none"}};
}

}  // namespace mov::app
