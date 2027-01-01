// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/query.hpp"

#include <QDate>
#include <QDateTime>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTime>
#include <QTimeZone>
#include <QVariant>
#include <QtCore/QtLogging>
#include <QtCore/QtTypes>
#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "mov/app/choice_catalog.hpp"
#include "mov/app/clock.hpp"
#include "mov/app/details_words.hpp"
#include "mov/app/display_setting.hpp"
#include "mov/app/menu_list_model.hpp"
#include "mov/app/run_pairs.hpp"
#include "mov/app/saved_answers.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/app/to_qstring.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/view/civil_time.hpp"
#include "mov/view/coops_choice.hpp"
#include "mov/view/coops_menus.hpp"
#include "mov/view/edit_effect.hpp"
#include "mov/view/history_limit.hpp"
#include "mov/view/menu_rows.hpp"
#include "mov/view/network_table.hpp"
#include "mov/view/observed_choice.hpp"
#include "mov/view/pairing.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/range_preset.hpp"
#include "mov/view/saved_answer.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::app {

namespace {

[[nodiscard]] bool is_of_file(const view::StationChoice& station) {
  return std::holds_alternative<view::ProjectStation>(station);
}

/// A QML index as a row; nullopt for a negative one.
[[nodiscard]] std::optional<std::size_t> row_from_qml_index(int index) {
  if (index < 0) {
    return std::nullopt;
  }
  return static_cast<std::size_t>(index);
}

/// The quantity that a product shows; no quantity's for one that is compared
/// with no run.
[[nodiscard]] std::optional<core::QuantityId> shown_by(
    const view::CoopsChoice& choice) {
  const auto row =
      std::ranges::find(view::coops_observed_table, choice.product().choice,
                        &view::CoopsObservedRow::product);
  const auto* const quantity = row != view::coops_observed_table.end()
                                   ? std::get_if<core::Quantity>(&row->series)
                                   : nullptr;
  return quantity != nullptr ? std::optional{core::QuantityId{*quantity}}
                             : std::nullopt;
}

void warn_no_such_row(const char* what) {
  qWarning("query: no such %s row; nothing changed", what);
}

/// Why a CO-OPS station has no menus, as the Parameter field says it.
[[nodiscard]] QString unlisted_note(view::UnlistedReason reason) {
  switch (reason) {
    case view::UnlistedReason::no_catalog:
      return QStringLiteral("Waiting for the CO-OPS station list");
    case view::UnlistedReason::not_in_catalog:
      return QStringLiteral("Not in the CO-OPS station list");
    case view::UnlistedReason::offers_nothing:
      return QStringLiteral("No products offered");
  }
  std::unreachable();  // the switch is total
}

/// What `coops` shows, on `datum`; nullopt where the station does not have it.
[[nodiscard]] std::optional<view::CoopsChoice> on_datum(
    const view::CoopsChoice& coops, core::coops::Datum datum,
    view::DatumBy by) {
  return view::CoopsChoice::wished(
      coops.station(), coops.caps(),
      {.product = coops.product().choice, .datum = datum, .datum_by = by});
}

}  // namespace

Query::Query(const Selection& selection, Sources sources, const Clock& clock,
             const DisplaySetting& display, QObject* parent)
    : RangeField{clock, display, parent},
      selection_{&selection},
      layers_{&sources.layers},
      pairs_{&sources.pairs},
      saved_{&sources.saved} {
  on_selection_changed();
  QObject::connect(selection_, &Selection::changed, this,
                   &Query::on_selection_changed);
  QObject::connect(layers_, &StationLayers::installed, this,
                   &Query::on_catalog_installed);
  QObject::connect(pairs_, &RunPairs::changed, this, &Query::on_pairs_changed);
  QObject::connect(saved_, &SavedAnswers::replaced, this,
                   [this] { picked_since_opening_ = false; });
  QObject::connect(this, &Query::menusChanged, this, &Query::rangeNotesChanged);
  QObject::connect(this, &Query::choiceChanged, this,
                   &Query::rangeNotesChanged);
}

Query::~Query() = default;

void Query::refresh_menus() {
  products_.set_menu(view::product_menu(request_.station));
  datums_.set_menu(view::datum_menu(request_.station));
}

void Query::set_station(view::Relisted<view::StationChoice> station) {
  const bool file_before = is_of_file(request_.station);
  request_.station = std::move(station.choice);
  gone_ = station.gone;
  refresh_menus();
  Q_EMIT menusChanged();
  Q_EMIT choiceChanged();
  if (is_of_file(request_.station) != file_before) {
    Q_EMIT rangeChanged();
  }
}

void Query::on_selection_changed() {
  const std::optional<view::StationRef> selected = selection_->station();
  const auto given = std::exchange(next_, std::nullopt);
  awaits_run_ = false;
  set_station(given and view::station_of(*given) == selected
                  ? listed(view::station_choice(*given))
                  : start_of(selected));
  Q_EMIT stationChanged();
}

view::Relisted<view::StationChoice> Query::start_of(
    const std::optional<view::StationRef>& selected) {
  const auto saved = selected.and_then([this](const view::StationRef& station) {
    return saved_choice_of(station);
  });
  if (saved) {
    return {.choice = view::station_choice(saved->choice), .gone = saved->gone};
  }
  return {
      .choice = start_beside_run(with_run_quantity(
          view::start_choice(selected, choice_catalog(*layers_), picked_datum_),
          pairs_->inputs())),
      .gone = std::nullopt};
}

view::MemberChoice Query::first_choice_of(
    const view::StationRef& station, std::optional<view::LayerId> run) const {
  const io::CoopsCatalog* const catalog = choice_catalog(*layers_);
  const auto start_beside = [&](const view::PairingInputs& inputs) {
    const view::StationChoice start = with_run_quantity(
        view::start_choice(station, catalog, picked_datum_), inputs);
    return view::as_member(beside_run(start, inputs).choice)
        .value_or(view::start_member(station, catalog, picked_datum_));
  };
  const auto led = run.transform([this](view::LayerId one) {
    return view::led_by(pairs_->inputs(), one);
  });
  return led and not view::quantities_beside(*led, station).empty()
             ? start_beside(*led)
             : start_beside(pairs_->inputs());
}

view::MemberChoice Query::on_datum_of(view::LayerId run,
                                      const view::MemberChoice& choice) const {
  const auto* const coops = std::get_if<view::CoopsChoice>(&choice);
  const auto range = core::range_at(request_.range, clock().now());
  if (coops == nullptr or coops->datum_by() == view::DatumBy::user or
      not range) {
    return choice;
  }
  const view::DatumBeside beside = view::datum_beside(
      view::led_by(pairs_->inputs(), run), view::station_of(choice), *range);
  const auto* const datum = std::get_if<core::coops::Datum>(&beside);
  const auto on_it = datum != nullptr
                         ? on_datum(*coops, *datum, view::DatumBy::follows_run)
                         : std::nullopt;
  return on_it ? view::MemberChoice{*on_it} : choice;
}

std::optional<view::MemberChoice> Query::choice_for(
    const view::StationRef& station, const view::ComparedWith& what,
    const view::PairingInputs& inputs) const {
  const auto range = core::range_at(request_.range, clock().now());
  const auto choice = range ? view::observed_choice(inputs, station, what,
                                                    *range, picked_datum_)
                            : std::nullopt;
  return choice ? std::optional{choice->first} : std::nullopt;
}

view::StationChoice Query::with_run_quantity(
    view::StationChoice start, const view::PairingInputs& inputs) const {
  const std::optional<view::MemberChoice> of_station = view::as_member(start);
  if (not of_station or is_of_file(start)) {
    return start;
  }
  const view::StationRef station = view::station_of(*of_station);
  const std::vector<core::QuantityId> quantities =
      view::quantities_beside(inputs, station);
  const auto* const coops = std::get_if<view::CoopsChoice>(&start);
  const bool has_it =
      coops != nullptr and std::ranges::contains(quantities, shown_by(*coops));
  if (quantities.empty() or has_it) {
    return start;
  }
  const auto with_it = choice_for(station, quantities.front(), inputs);
  return with_it ? view::station_choice(*with_it) : start;
}

void Query::show_compared(const view::ComparedWith& what) {
  const std::optional<view::StationRef> station = selection_->station();
  if (const auto choice = station.and_then([&](const view::StationRef& ref) {
        return choice_for(ref, what, pairs_->inputs());
      })) {
    start_with(*choice);
  }
}

void Query::show_on(core::coops::Datum datum) {
  pick_datum(datum);
  const auto* const coops = std::get_if<view::CoopsChoice>(&request_.station);
  if (coops == nullptr) {
    return;
  }
  if (const auto on_it = on_datum(*coops, datum, view::DatumBy::user)) {
    start_with(*on_it);
  }
}

void Query::pick_datum(std::optional<core::coops::Datum> datum) {
  picked_datum_ = datum;
  picked_since_opening_ = true;
  Q_EMIT datumPicked();
}

Query::BesideRun Query::beside_run(view::StationChoice start,
                                   const view::PairingInputs& inputs) const {
  const auto* const coops = std::get_if<view::CoopsChoice>(&start);
  const auto range = core::range_at(request_.range, clock().now());
  if (coops == nullptr or coops->datum_by() != view::DatumBy::by_default or
      not range) {
    return {.choice = std::move(start)};
  }
  const view::DatumBeside beside = view::datum_beside(
      inputs, view::CatalogRef<core::provider::Coops>{.id = coops->station()},
      *range);
  const auto* const datum = std::get_if<core::coops::Datum>(&beside);
  if (datum == nullptr) {
    return {.choice = std::move(start),
            .awaits_run = std::holds_alternative<view::Undecided>(beside)};
  }
  const auto on_it = on_datum(*coops, *datum, view::DatumBy::follows_run);
  return {.choice = on_it ? view::StationChoice{*on_it} : std::move(start)};
}

view::StationChoice Query::start_beside_run(view::StationChoice start) {
  BesideRun beside = beside_run(std::move(start), pairs_->inputs());
  awaits_run_ = beside.awaits_run;
  return std::move(beside.choice);
}

void Query::on_pairs_changed() {
  if (not awaits_run_) {
    return;
  }
  view::StationChoice choice = start_beside_run(request_.station);
  if (choice != request_.station) {
    set_station({.choice = std::move(choice), .gone = gone_});
    Q_EMIT requestEdited();
  }
}

std::optional<view::Relisted<view::MemberChoice>> Query::saved_choice_of(
    const view::StationRef& station) const {
  return saved_->choice_of(station, request_.range)
      .transform([this](const view::SavedChoice& saved) {
        return view::choose_again(
            saved, choice_catalog(*layers_),
            picked_since_opening_ ? picked_datum_ : std::nullopt);
      });
}

void Query::start_with(view::MemberChoice made) {
  if (view::station_of(made) != selection_->station()) {
    next_ = std::move(made);
    return;
  }
  view::Relisted<view::StationChoice> given =
      listed(view::station_choice(made));
  if (given.choice == request_.station) {
    // What it is already, perhaps in place of what is gone.
    if (std::exchange(gone_, given.gone) != given.gone) {
      Q_EMIT choiceChanged();
    }
    return;
  }
  awaits_run_ = false;
  // All that is chosen of a buoy is the column shown.
  const bool only_shown =
      std::holds_alternative<view::NdbcChoice>(given.choice);
  set_station(std::move(given));
  if (only_shown) {
    Q_EMIT displayChanged();
  } else {
    Q_EMIT requestEdited();
  }
}

void Query::restore(const core::QueryRange& range,
                    std::optional<core::coops::Datum> picked) {
  picked_datum_ = picked;
  picked_since_opening_ = false;
  choose(range);
}

view::Relisted<view::StationChoice> Query::listed(
    const view::StationChoice& choice) const {
  const io::CoopsCatalog* const catalog = choice_catalog(*layers_);
  return catalog != nullptr ? view::relist(choice, *catalog, picked_datum_)
                            : view::Relisted<view::StationChoice>{
                                  .choice = choice, .gone = std::nullopt};
}

void Query::on_catalog_installed(core::DataSource source) {
  if (source != core::DataSource::noaa_coops) {
    return;
  }
  view::Relisted<view::StationChoice> relisted = listed(request_.station);
  const auto* const waited =
      std::get_if<view::CoopsUnlisted>(&request_.station);
  if (waited != nullptr and not waited->wish) {
    // It starts only now.
    relisted.choice = start_beside_run(
        with_run_quantity(std::move(relisted.choice), pairs_->inputs()));
  }
  if (relisted.choice == request_.station) {
    return;
  }
  if (not relisted.gone) {
    relisted.gone = gone_;  // of an earlier catalog, and gone still
  }
  set_station(std::move(relisted));
  Q_EMIT requestEdited();
}

void Query::adopt(const core::StationId<core::provider::Usgs>& station,
                  core::usgs::SiteSeries site) {
  const auto today = std::chrono::floor<std::chrono::days>(clock().now());
  if (auto adopted = view::adopt_series(request_.station, station,
                                        std::move(site), today)) {
    set_station({.choice = *std::move(adopted), .gone = gone_});
  }
}

void Query::announce(view::EditEffect effect, void (Query::*notify)(),
                     const char* what) {
  switch (effect) {
    case view::EditEffect::request_edited:
      refresh_menus();
      Q_EMIT(this->*notify)();
      Q_EMIT requestEdited();
      return;
    case view::EditEffect::display_changed:
      refresh_menus();
      Q_EMIT(this->*notify)();
      Q_EMIT displayChanged();
      return;
    case view::EditEffect::choice_changed:
      refresh_menus();
      Q_EMIT(this->*notify)();
      return;
    case view::EditEffect::no_such_row:
      warn_no_such_row(what);
      return;
    case view::EditEffect::unchanged:
      return;
  }
}

bool Query::of_files() const { return is_of_file(request_.station); }

core::QueryRange Query::asked_range() const { return request_.range; }

void Query::choose(const core::QueryRange& range) {
  announce(view::set_range(request_, range), &Query::rangeChanged, "range");
}

void Query::fetch(const core::QueryRange& range) {
  choose(range);
  Q_EMIT fetchAsked();
}

void Query::chooseProduct(int row) {
  const auto r = row_from_qml_index(row);
  const view::EditEffect effect =
      r ? view::choose_product(request_, *r) : view::EditEffect::no_such_row;
  forget_gone(effect);
  announce(effect, &Query::choiceChanged, "product");
}

void Query::forget_gone(view::EditEffect effect) {
  if (effect != view::EditEffect::no_such_row) {
    gone_.reset();
  }
}

void Query::chooseDatum(int row) {
  const auto r = row_from_qml_index(row);
  const view::EditEffect effect =
      r ? view::choose_datum(request_, *r) : view::EditEffect::no_such_row;
  // Also the datum there already: the user may want it in place of one that
  // this station does not serve.
  if (effect != view::EditEffect::no_such_row) {
    pick_datum(view::chosen_datum(request_.station));
  }
  forget_gone(effect);
  announce(effect, &Query::choiceChanged, "datum");
}

std::optional<view::Network> Query::network() const {
  return view::source_of(request_.station).and_then(&view::network_index);
}

view::DayLimits Query::day_limits(std::chrono::sys_days today) const {
  return view::day_limits(request_.station, today);
}

QString Query::rangeNote() const {
  return of_files() ? QStringLiteral("A file's series cover their own times")
                    : QString{};
}

QString Query::historyNote() const {
  const auto n = network();
  return n ? QString::fromStdString(
                 view::history_note(n->label(), view::history_limit(*n)))
           : QString{};
}

bool Query::seriesPending() const {
  return view::series_pending(request_.station);
}

QString Query::parameterNote() const {
  const view::StationChoice& station = request_.station;
  if (view::series_pending(station)) {
    return QStringLiteral("Loading the site's series…");
  }
  if (const auto* unlisted = std::get_if<view::CoopsUnlisted>(&station)) {
    return unlisted_note(unlisted->reason);
  }
  if (std::holds_alternative<view::ProjectStation>(station)) {
    return QStringLiteral("Every series of the file");
  }
  return {};
}

bool Query::datumApplies() const {
  return view::datum_applies(request_.station);
}

QString Query::datumNote() const {
  if (datums_.total() == 0 or datumApplies()) {
    return {};
  }
  return QStringLiteral("%1 takes no datum").arg(products_.chosenLabel());
}

QString Query::goneNote() const {
  return gone_ ? QStringLiteral("This station no longer offers %1")
                     .arg(gone_label(*gone_))
               : QString{};
}

}  // namespace mov::app
