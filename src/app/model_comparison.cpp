// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/model_comparison.hpp"

#include <QFuture>
#include <QObject>
#include <algorithm>
#include <cstddef>
#include <iterator>
#include <memory>
#include <optional>
#include <ranges>
#include <utility>
#include <variant>
#include <vector>

#include "mov/app/chart_content.hpp"
#include "mov/app/data_state.hpp"
#include "mov/app/display_task.hpp"
#include "mov/app/displayed.hpp"
#include "mov/app/pair_fetch.hpp"
#include "mov/app/plain_line.hpp"
#include "mov/app/project_layer.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/query.hpp"
#include "mov/app/run_pairs.hpp"
#include "mov/app/station_fetch.hpp"
#include "mov/core/filter_map.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/time.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/providers/take_finished.hpp"
#include "mov/view/adjusted_table.hpp"
#include "mov/view/observed_choice.hpp"
#include "mov/view/pairing.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/saved_answer.hpp"
#include "mov/view/series_display.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::app {

namespace {

const core::QuantityId water_level{core::Quantity::water_level};

/// What of `gauge` is asked for `what`; nullopt for a layer's station, and for
/// a quantity that no network has.
[[nodiscard]] std::optional<view::SeriesOfGauge> series_of_gauge(
    const view::StationRef& gauge, const view::ComparedWith& what) {
  const auto series = std::visit(
      core::Overloaded{[](const core::QuantityId& quantity) {
                         const auto* const known =
                             std::get_if<core::Quantity>(&quantity);
                         return known != nullptr
                                    ? std::optional{view::GaugeSeries{*known}}
                                    : std::nullopt;
                       },
                       [](view::PredictedTide tide) {
                         return std::optional{view::GaugeSeries{tide}};
                       }},
      what);
  const auto ref = std::visit(
      core::Overloaded{[](const view::ProjectStationRef&) {
                         return std::optional<view::GaugeRef>{};
                       },
                       []<class P>(const view::CatalogRef<P>& catalog) {
                         return std::optional<view::GaugeRef>{catalog};
                       }},
      gauge);
  return ref and series ? std::optional{view::SeriesOfGauge{.gauge = *ref,
                                                            .series = *series}}
                        : std::nullopt;
}

[[nodiscard]] const core::QuantityId& quantity_of(
    const view::ShownSeries& series) {
  return series.series().meta().quantity();
}

/// Whether both are the same line, whatever its series are now.
[[nodiscard]] bool same_line(const Beside& a, const Beside& b) {
  return std::visit(
      core::Overloaded{
          // A run is the same whatever it is compared with.
          [](const RunLine& x, const RunLine& y) {
            return x.station == y.station;
          },
          [](const FileGauge& x, const FileGauge& y) { return x == y; },
          [](const NetworkGauge& x, const NetworkGauge& y) {
            return x.station == y.station and
                   view::same_choice(x.asked, y.asked);
          },
          [](const auto&, const auto&) { return false; }},
      a.who, b.who);
}

/// Whether lines() has the same of both.
[[nodiscard]] bool drawn_alike(const Beside& a, const Beside& b) {
  return same_line(a, b) and a.series == b.series and a.landed == b.landed;
}

[[nodiscard]] bool is_run(const Beside& beside) {
  return std::holds_alternative<RunLine>(beside.who);
}

}  // namespace

view::StationRef station_of(const Beside& beside) {
  return std::visit(
      [](const auto& who) { return view::StationRef{who.station}; },
      beside.who);
}

std::optional<ComparisonSubject> comparison_subject(const Arrival& arrival,
                                                    const Displayed& shown) {
  const std::optional<core::TimeRange> span = shown.chart().span();
  const auto* const project = std::get_if<ProjectArrival>(&arrival);
  if (project != nullptr and is_of_run(*project)) {
    const auto quantities = view::compared_quantities(
        view::AdjustedTable{project->raw.layer->table, project->raw.settings});
    return quantities.empty()
               ? std::nullopt
               : std::optional{ComparisonSubject{.station = project->station,
                                                 .quantity = quantities.front(),
                                                 .span = span}};
  }
  const std::vector<view::ShownSeries>& series_shown = shown.series().series;
  const auto first = std::ranges::find_if_not(
      series_shown, [](const view::ShownSeries& series) {
        return core::is_direction(quantity_of(series));
      });
  if (first == series_shown.end()) {
    return std::nullopt;
  }
  return ComparisonSubject{
      .station = station_of(arrival),
      .quantity = first->role() == view::SeriesRole::predicted
                      ? water_level
                      : quantity_of(*first),
      .span = span};
}

std::optional<RunLook> look_of(const ProjectLayer& layer) {
  const StationLayer* const stations = stations_of(layer);
  return stations == nullptr
             ? std::nullopt
             : std::optional{RunLook{.name = layer.name,
                                     .color = stations->set().color,
                                     .line = stations->set().line}};
}

ChartSeries in_look(ChartSeries series, const RunLook& look) {
  series.color = look.color;
  series.line = look.line;
  series.label = look.name;
  return series;
}

ModelComparison::ModelComparison(Sources sources, FetchProviders providers,
                                 const Clock& clock, TimerSource& timers,
                                 QObject* parent)
    : QObject{parent},
      pairs_{&sources.pairs},
      layers_{&sources.layers},
      query_{&sources.query},
      saved_{&sources.saved},
      pair_{providers, sources.saved, clock, timers} {
  QObject::connect(pairs_, &RunPairs::changed, this, &ModelComparison::update);
  QObject::connect(&pair_, &PairFetch::changed, this, [this] {
    state_changed_ = true;
    update();
  });
  QObject::connect(&pair_, &PairFetch::progressed, this, [this] {
    end_renewal();
    Q_EMIT stateChanged();
  });
  QObject::connect(query_, &Query::datumPicked, this, &ModelComparison::update);
  // Another session: its gauges are asked by its own answers first.
  QObject::connect(&sources.saved, &SavedAnswers::replaced, pairs_,
                   &RunPairs::forget_without);
}

ModelComparison::~ModelComparison() = default;

void ModelComparison::show(std::optional<ComparisonSubject> subject) {
  if (subject != subject_) {
    subject_ = std::move(subject);
    lines_changed_ = true;  // perhaps in another span
    cache_ = providers::CacheUse::read;
    update();
  }
}

void ModelComparison::set_units(core::UnitSystem units) {
  if (std::exchange(units_, units) != units) {
    update();
  }
}

// ---- What stands beside -----------------------------------------------------

void ModelComparison::update() {
  if (updating_) {
    again_ = true;
    return;
  }
  updating_ = true;
  const std::optional<view::Pairing> before = pairing_;
  // A loop: a gauge that has no data makes another the partner. It ends, as
  // each is found without them once.
  do {
    again_ = false;
    work_out();
  } while (again_);
  updating_ = false;
  end_renewal();
  state_changed_ = state_changed_ or pairing_ != before;
  tell();
}

void ModelComparison::end_renewal() {
  if (not pair_.progress()) {
    cache_ = providers::CacheUse::read;
  }
}

void ModelComparison::work_out() {
  pairing_ = subject_.and_then([this](const ComparisonSubject& subject) {
    const auto* const own =
        std::get_if<view::ProjectStationRef>(&subject.station);
    return own != nullptr
               ? view::pairing_of(pairs_->inputs(), *own, subject.quantity)
               : std::nullopt;
  });
  ask_gauge();
  take(wanted());
}

const view::ProjectStationRef* ModelComparison::paired_run() const {
  return pairing_ and subject_
             ? std::get_if<view::ProjectStationRef>(&subject_->station)
             : nullptr;
}

std::optional<PairQuestion> ModelComparison::question_of(
    const view::Paired& paired) const {
  const std::optional<view::SeriesOfGauge> series =
      series_of_gauge(paired.station, paired.against);
  const std::optional<core::TimeRange> range =
      view::run_times(pairs_->inputs(), *paired_run());
  if (not series or not range) {
    return std::nullopt;
  }
  return view::observed_choice(pairs_->inputs(), paired.station, paired.against,
                               *range, query_->picked_datum())
      .transform([&](view::ObservedChoice choice) {
        return PairQuestion{
            .choice = std::move(choice), .series = *series, .range = *range};
      });
}

void ModelComparison::ask_gauge() {
  const auto* const paired =
      pairing_ ? std::get_if<view::Paired>(&*pairing_) : nullptr;
  RequestBudget* const budget =
      paired != nullptr and cache_ == providers::CacheUse::read
          ? saved_->budget_for(*paired_run())
          : nullptr;
  pair_.ask(paired != nullptr ? question_of(*paired) : std::nullopt, cache_,
            budget);
  if (const auto* const none = std::get_if<HasNone>(&pair_.state())) {
    pairs_->note_without(HasNone{*none});  // whose slots can ask another
  }
}

std::optional<Derivation> ModelComparison::of_layer(
    const view::ProjectStationRef& station) const {
  return series_of(*layers_, station).transform([this](ProjectSeries series) {
    return Derivation{.source = std::move(series),
                      .inputs = {.units = units_, .column = std::nullopt}};
  });
}

std::optional<Beside> ModelComparison::of_file(
    const view::ProjectStationRef& station) const {
  return of_layer(station).transform([&station](Derivation of) {
    return Beside{.who = FileGauge{.station = station},
                  .of = std::move(of),
                  .series = nullptr};
  });
}

std::optional<Beside> ModelComparison::of_network() const {
  const FetchedArrival* const here = pair_.arrival();
  if (here == nullptr) {
    return std::nullopt;
  }
  const view::StationChoice& choice = here->request.station;
  const auto* const buoy = std::get_if<view::NdbcChoice>(&choice);
  return view::as_member(choice).transform(
      [&](const view::MemberChoice& asked) {
        return Beside{
            .who = NetworkGauge{.station = here->station,
                                .asked = view::saved_choice(asked)},
            .of = {.source = source_of(*here),
                   .inputs = {.units = units_,
                              .column = buoy != nullptr ? buoy->column
                                                        : std::nullopt}},
            .series = nullptr};
      });
}

std::vector<Beside> ModelComparison::runs_beside(
    const view::StationRef& observed, const core::QuantityId& quantity) const {
  // The shown run is on the chart already.
  const view::ProjectStationRef* const own = paired_run();
  return core::filter_map(
      view::shown_runs_beside(pairs_->inputs(), observed, quantity),
      [this, own](const view::RunBeside& run) -> std::optional<Beside> {
        if (own != nullptr and run.layer == own->layer) {
          return std::nullopt;
        }
        const view::RunStation at = view::drawn_station(run, std::nullopt);
        return of_layer(at.station).transform([&](Derivation of) {
          return Beside{.who = RunLine{.station = at.station,
                                       .against = run.against,
                                       .distance = at.distance},
                        .of = std::move(of),
                        .series = nullptr};
        });
      });
}

std::vector<Beside> ModelComparison::wanted() const {
  if (not subject_) {
    return {};
  }
  if (not pairing_) {
    return runs_beside(subject_->station, subject_->quantity);
  }
  const auto* const paired = std::get_if<view::Paired>(&*pairing_);
  if (paired == nullptr) {
    return {};
  }
  const auto* const in_file =
      std::get_if<view::ProjectStationRef>(&paired->station);
  std::vector<Beside> beside = runs_beside(paired->station, subject_->quantity);
  if (auto gauge = in_file != nullptr ? of_file(*in_file) : of_network()) {
    beside.insert(beside.begin(), *std::move(gauge));
  }
  return beside;
}

void ModelComparison::take(std::vector<Beside> next) {
  std::vector<Beside> before = std::exchange(beside_, {});
  std::ranges::transform(
      next, std::back_inserter(beside_), [&before](Beside& beside) {
        const auto was = std::ranges::find_if(
            before, [&](const Beside& b) { return same_line(b, beside); });
        if (was != before.end()) {
          beside.landed = was->landed and was->of == beside.of;
          beside.series = was->series;
        }
        return std::move(beside);
      });
  lines_changed_ =
      lines_changed_ or not std::ranges::equal(before, beside_, drawn_alike);
  // What has its series on the way already is not among those: on_derived
  // takes the first that come.
  const auto on_the_way = [&before](const Beside& beside) {
    return std::ranges::any_of(before, [&beside](const Beside& was) {
      return not was.landed and station_of(was) == station_of(beside) and
             was.of == beside.of;
    });
  };
  // By value: a task that is done at once changes beside_.
  const auto missing =
      core::to_vector(beside_ | std::views::filter([&](const Beside& beside) {
                        return not beside.landed and not on_the_way(beside);
                      }));
  drop_on_pool(std::move(before));
  std::ranges::for_each(missing,
                        [this](const Beside& beside) { derive(beside); });
}

void ModelComparison::derive(const Beside& beside) {
  derive_on_pool(beside.of).then(
      this, [this, station = station_of(beside),
             of = beside.of](QFuture<DerivedResult> made) {
        DerivedResult series = providers::take_finished(made);
        on_derived(station, of, series ? *std::move(series) : nullptr);
      });
}

void ModelComparison::on_derived(
    const view::StationRef& station, const Derivation& of,
    std::shared_ptr<const view::DisplayedSeries> series) {
  const auto beside =
      std::ranges::find_if(beside_, [&](const Beside& candidate) {
        return station_of(candidate) == station and candidate.of == of and
               not candidate.landed;
      });
  if (beside == beside_.end()) {
    drop_on_pool(std::move(series));  // another one is shown by now
    return;
  }
  // Null where the memory ran out: then it has no line (GaugeNotDrawn).
  drop_on_pool(std::exchange(beside->series, std::move(series)));
  beside->landed = true;
  lines_changed_ = true;
  if (not updating_) {
    tell();
  }
}

// ---- The lines --------------------------------------------------------------

bool ModelComparison::settling() const {
  return std::ranges::any_of(beside_, [](const Beside& beside) {
    return beside.series != nullptr and not beside.landed;
  });
}

void ModelComparison::tell() {
  const GaugeStatus now = status_now();
  // Both, before a slot can ask for more.
  const bool state = std::exchange(state_changed_, false) or now != gauge_;
  gauge_ = now;
  const bool lines = lines_changed_ and not settling();
  lines_changed_ = lines_changed_ and not lines;
  if (state) {
    Q_EMIT stateChanged();
  }
  if (lines) {
    Q_EMIT linesChanged();
  }
}

std::vector<ChartSeries> ModelComparison::lines_of(const Beside& beside) const {
  const view::StationRef owner = station_of(beside);
  const auto* const station = std::get_if<view::ProjectStationRef>(&owner);
  const ProjectLayer* const layer =
      station != nullptr ? layers_->find(station->layer) : nullptr;
  if (beside.series == nullptr or not subject_ or not subject_->span or
      (station != nullptr and layer == nullptr)) {
    return {};
  }
  const std::optional<RunLook> look =
      is_run(beside) and layer != nullptr ? look_of(*layer) : std::nullopt;
  // Of a gauge the prediction and the residual, too, which nothing else has.
  const auto is_compared = [&](const view::ShownSeries& series) {
    return quantity_of(series) == subject_->quantity or
           (not is_run(beside) and
            (series.role() == view::SeriesRole::predicted or
             series.role() == view::SeriesRole::residual));
  };
  const auto is_in_span = [&](const view::ShownSeries& series) {
    return view::peak_of(series, subject_->span).has_value();
  };
  return core::to_vector(
      beside.series->series | std::views::filter(is_compared) |
      std::views::filter(is_in_span) |
      std::views::transform([&](const view::ShownSeries& series) {
        ChartSeries line{
            .series = std::shared_ptr<const view::ShownSeries>{beside.series,
                                                               &series},
            .owner = owner,
            .color = series.color(),
            .label = plain_line(view::series_label(series)),
            .starts_visible = series.visible(),
            .debut = std::nullopt,
            .line = layers_->line_style(owner)};
        return look ? in_look(std::move(line), *look) : line;
      }));
}

std::optional<std::vector<ChartSeries>> ModelComparison::lines() const {
  if (settling()) {
    return std::nullopt;
  }
  const std::size_t room = max_runs - (paired_run() != nullptr ? 1 : 0);
  // The gauge is first of all.
  const std::size_t gauges = beside_.empty() or is_run(beside_.front()) ? 0 : 1;
  std::vector<ChartSeries> all;
  std::ranges::for_each(
      beside_ | std::views::take(static_cast<std::ptrdiff_t>(gauges + room)),
      [&](const Beside& beside) {
        std::ranges::move(lines_of(beside), std::back_inserter(all));
      });
  return all;
}

// ---- The gauge --------------------------------------------------------------

bool ModelComparison::gauge_stands() const noexcept {
  return std::holds_alternative<GaugeShown>(gauge_) or
         std::holds_alternative<GaugeAwaited>(gauge_) or
         std::holds_alternative<GaugeInMemory>(gauge_);
}

GaugeStatus ModelComparison::status_now() const {
  if (not pairing_) {
    return NothingToCompare{};
  }
  return std::visit(
      core::Overloaded{
          [this](const view::Paired& paired) { return status_of(paired); },
          [this](const view::NoneNear&) {
            if (const auto without = gauge_without_data()) {
              return GaugeStatus{GaugeWithoutData{.station = *without}};
            }
            const auto of_another_time = nearest_of_another_time();
            return of_another_time
                       ? GaugeStatus{GaugeOfAnotherTime{.station =
                                                            *of_another_time}}
                       : GaugeStatus{
                             NoGaugeNear{.within = pairs_->inputs().tolerance}};
          },
          [](const view::Undecided&) { return GaugeStatus{ListsAwaited{}}; },
          [](const view::PairGone& gone) {
            return GaugeStatus{ChosenGaugeGone{.why = gone.why}};
          },
          [](const view::UnpairedByUser&) {
            return GaugeStatus{NothingToCompare{}};
          }},
      *pairing_);
}

GaugeStatus ModelComparison::status_of(const view::Paired& paired) const {
  const view::StationRef& station = paired.station;
  const auto drawn = [&] { return drawn_status(station); };
  return std::visit(
      core::Overloaded{[&](const NotAsked&) { return drawn(); },
                       [&](const PairHere&) { return drawn(); },
                       [&](const StandsIn&) { return drawn(); },
                       [&](const Loading&) {
                         return GaugeStatus{GaugeAwaited{.station = station}};
                       },
                       [&](const HasNone&) {
                         return GaugeStatus{
                             GaugeWithoutData{.station = station}};
                       },
                       [&](const auto& ended) {
                         return GaugeStatus{
                             GaugeUnanswered{.station = station, .why = ended}};
                       }},
      pair_.state());
}

GaugeStatus ModelComparison::drawn_status(
    const view::StationRef& station) const {
  if (beside_.empty() or is_run(beside_.front())) {
    return NothingToCompare{};  // a run without a time asks for none
  }
  const Beside& gauge = beside_.front();
  if (gauge.series == nullptr and not gauge.landed) {
    // To the user a network's gauge is fetched until its line is there.
    return std::holds_alternative<NetworkGauge>(gauge.who)
               ? GaugeStatus{GaugeAwaited{.station = station}}
               : GaugeStatus{GaugeInMemory{.station = station}};
  }
  if (gauge.series == nullptr) {
    return GaugeNotDrawn{.station = station};
  }
  return lines_of(gauge).empty()
             ? GaugeStatus{GaugeOfAnotherTime{.station = station}}
             : GaugeStatus{GaugeShown{.station = station}};
}

std::optional<view::StationRef> ModelComparison::nearest_of_another_time()
    const {
  const view::ProjectStationRef* const run = paired_run();
  if (not subject_ or run == nullptr) {
    return std::nullopt;
  }
  const std::vector<view::Nearby> near =
      view::within_reach(pairs_->inputs(), *run, subject_->quantity);
  return near.empty() ? std::nullopt : std::optional{near.front().station};
}

std::optional<view::StationRef> ModelComparison::gauge_without_data() const {
  if (not subject_ or not pairing_ or
      not std::holds_alternative<view::NoneNear>(*pairing_) or
      pairs_->inputs().without.empty()) {
    return std::nullopt;
  }
  view::PairingInputs unasked = pairs_->inputs();
  unasked.without.clear();
  const std::optional<view::Pairing> pairing =
      view::pairing_of(unasked, *paired_run(), subject_->quantity);
  const auto* const paired =
      pairing ? std::get_if<view::Paired>(&*pairing) : nullptr;
  return paired != nullptr ? std::optional{paired->station} : std::nullopt;
}

bool ModelComparison::can_refresh() const {
  return pairing_ and (not std::holds_alternative<NotAsked>(pair_.state()) or
                       std::holds_alternative<GaugeWithoutData>(gauge_));
}

void ModelComparison::refresh() {
  if (not can_refresh()) {
    return;
  }
  cache_ = providers::CacheUse::renew;
  if (std::holds_alternative<NotAsked>(pair_.state())) {
    pairs_->forget_without();  // which has the nearest asked again
  } else {
    pair_.refresh();
  }
}

void ModelComparison::cancel() { pair_.cancel(); }

}  // namespace mov::app
