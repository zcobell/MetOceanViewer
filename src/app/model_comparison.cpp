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
#include "mov/app/project_layer.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/query.hpp"
#include "mov/app/run_pairs.hpp"
#include "mov/app/station_fetch.hpp"
#include "mov/app/to_qstring.hpp"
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

constexpr core::QuantityId water_level{core::Quantity::water_level};

/// What a gauge's answer to `what` must have in it.
[[nodiscard]] core::QuantityId wanted_of(const view::ComparedWith& what) {
  return std::visit(
      core::Overloaded{
          [](const core::QuantityId& quantity) { return quantity; },
          [](view::PredictedTide) {
            return core::QuantityId{core::Quantity::water_level_prediction};
          }},
      what);
}

/// What was asked of `gauge` for `what`, as RunPairs keeps it; nullopt for a
/// layer's station and for a quantity that no network has.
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

/// As many of a list of runs as a chart has room for beside `others`.
[[nodiscard]] constexpr auto first_runs(std::size_t others) {
  return std::views::take(
      static_cast<std::ptrdiff_t>(ModelComparison::max_runs - others));
}

}  // namespace

std::optional<ComparisonSubject> comparison_subject(
    const Arrival& arrival, const view::DisplayedSeries& shown) {
  const auto* const project = std::get_if<ProjectArrival>(&arrival);
  if (project != nullptr and is_of_run(*project)) {
    const auto quantities = view::compared_quantities(
        view::AdjustedTable{project->raw.layer->table, project->raw.settings});
    return quantities.empty() ? std::nullopt
                              : std::optional{ComparisonSubject{
                                    .station = project->station,
                                    .quantity = quantities.front()}};
  }
  const auto first = std::ranges::find_if_not(
      shown.series, [](const view::ShownSeries& series) {
        return core::is_direction(quantity_of(series));
      });
  if (first == shown.series.end()) {
    return std::nullopt;
  }
  return ComparisonSubject{
      .station = station_of(arrival),
      .quantity = first->role() == view::SeriesRole::predicted
                      ? water_level
                      : quantity_of(*first)};
}

ChartSeries as_run_line(ChartSeries series, const ProjectLayer& layer) {
  if (const StationLayer* const stations = stations_of(layer)) {
    series.color = stations->set().color;
    series.line = stations->set().line;
    series.label = layer.name;
  }
  return series;
}

ModelComparison::ModelComparison(Sources sources, FetchProviders providers,
                                 const Clock& clock, TimerSource& timers,
                                 QObject* parent)
    : QObject{parent},
      pairs_{&sources.pairs},
      layers_{&sources.layers},
      query_{&sources.query},
      pair_{providers, sources.saved, clock, timers} {
  QObject::connect(pairs_, &RunPairs::changed, this, &ModelComparison::update);
  QObject::connect(&pair_, &PairFetch::changed, this, [this] {
    pair_changed_ = true;
    update();
  });
}

ModelComparison::~ModelComparison() = default;

void ModelComparison::show(std::optional<ComparisonSubject> subject) {
  if (subject != subject_) {
    subject_ = std::move(subject);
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
  if (std::exchange(pair_changed_, false) or pairing_ != before) {
    Q_EMIT stateChanged();
  }
  tell_lines();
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

void ModelComparison::ask_gauge() {
  const auto* const paired =
      pairing_ ? std::get_if<view::Paired>(&*pairing_) : nullptr;
  const auto question =
      paired == nullptr
          ? std::nullopt
          : view::run_times(pairs_->inputs(), *paired_run())
                .and_then([&](const core::TimeRange& range) {
                  return view::observed_choice(pairs_->inputs(),
                                               paired->station, paired->against,
                                               range, query_->picked_datum())
                      .transform([&](view::ObservedChoice choice) {
                        return PairQuestion{
                            .choice = std::move(choice),
                            .wanted = wanted_of(paired->against),
                            .range = range};
                      });
                });
  // A layer's station has its series in memory.
  const bool asks = question and view::is_fetched(question->choice.first);
  pair_.ask(asks ? question : std::nullopt);
  if (asks and std::holds_alternative<HasNone>(pair_.state())) {
    if (const auto series = series_of_gauge(paired->station, paired->against)) {
      pairs_->found_without(*series, question->range);
    }
  }
}

std::optional<ModelComparison::Beside> ModelComparison::of_layer(
    const view::ProjectStationRef& station,
    std::optional<view::LayerId> run) const {
  return series_of(*layers_, station).transform([&](ProjectSeries series) {
    return Beside{.station = station,
                  .run = run,
                  .of = {.source = std::move(series),
                         .inputs = {.units = units_, .column = std::nullopt}},
                  .asked = std::nullopt,
                  .series = nullptr};
  });
}

std::optional<ModelComparison::Beside> ModelComparison::of_gauge() const {
  const auto* const here = std::get_if<PairHere>(&pair_.state());
  if (here == nullptr) {
    return std::nullopt;
  }
  const view::StationChoice& choice = here->arrival.request.station;
  const auto* const buoy = std::get_if<view::NdbcChoice>(&choice);
  return Beside{.station = here->arrival.station,
                .run = std::nullopt,
                .of = {.source = source_of(here->arrival),
                       .inputs = {.units = units_,
                                  .column = buoy != nullptr ? buoy->column
                                                            : std::nullopt}},
                .asked = view::as_member(choice).transform(
                    [](const view::MemberChoice& asked) {
                      return view::saved_choice(asked);
                    }),
                .series = nullptr};
}

std::vector<ModelComparison::Beside> ModelComparison::runs_beside(
    const view::StationRef& observed, const core::QuantityId& quantity) const {
  // The shown run is on the chart already.
  const view::ProjectStationRef* const own = paired_run();
  const std::optional<view::LayerId> shown =
      own != nullptr ? std::optional{own->layer} : std::nullopt;
  const std::vector<view::RunBeside> runs =
      view::runs_beside(pairs_->inputs(), observed, quantity);
  return core::filter_map(
      runs | std::views::filter([&shown](const view::RunBeside& run) {
        return run.layer != shown;
      }) | first_runs(shown ? 1 : 0),
      [this](const view::RunBeside& run) {
        return of_layer(view::drawn_station(run, std::nullopt).station,
                        run.layer);
      });
}

std::vector<ModelComparison::Beside> ModelComparison::wanted() const {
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
  const std::optional<Beside> gauge =
      in_file != nullptr ? of_layer(*in_file, std::nullopt) : of_gauge();
  std::vector<Beside> beside = runs_beside(paired->station, subject_->quantity);
  if (gauge) {
    beside.insert(beside.begin(), *gauge);
  }
  return beside;
}

void ModelComparison::take(std::vector<Beside> next) {
  std::vector<Beside> before = std::exchange(beside_, {});
  std::ranges::transform(
      next, std::back_inserter(beside_), [&before](Beside& beside) {
        const auto was =
            std::ranges::find(before, beside.station, &Beside::station);
        const bool same_line =
            was != before.end() and was->run == beside.run and
            was->asked.has_value() == beside.asked.has_value() and
            (not beside.asked or view::same_choice(*was->asked, *beside.asked));
        if (same_line) {
          beside.landed = was->landed and was->of == beside.of;
          beside.series = was->series;
        }
        return std::move(beside);
      });
  // What has its series on the way already is not among those: on_derived
  // takes the first that come.
  const auto on_the_way = [&before](const Beside& beside) {
    return std::ranges::any_of(before, [&beside](const Beside& was) {
      return not was.landed and was.station == beside.station and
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
      this, [this, station = beside.station,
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
        return candidate.station == station and candidate.of == of and
               not candidate.landed;
      });
  if (beside == beside_.end()) {
    drop_on_pool(std::move(series));  // another one is shown by now
    return;
  }
  // Null where the memory ran out: then it has no line.
  drop_on_pool(std::exchange(beside->series, std::move(series)));
  beside->landed = true;
  if (not updating_) {
    tell_lines();
  }
}

// ---- The lines --------------------------------------------------------------

bool ModelComparison::settling() const {
  return std::ranges::any_of(beside_, [](const Beside& beside) {
    return beside.series != nullptr and not beside.landed;
  });
}

void ModelComparison::tell_lines() {
  if (not settling()) {
    Q_EMIT linesChanged();
  }
}

void ModelComparison::add_lines(const Beside& beside,
                                std::vector<ChartSeries>& lines) const {
  const auto* const station =
      std::get_if<view::ProjectStationRef>(&beside.station);
  const ProjectLayer* const layer =
      station != nullptr ? layers_->find(station->layer) : nullptr;
  if (beside.series == nullptr or (station != nullptr and layer == nullptr)) {
    return;
  }
  // Of a gauge the prediction and the residual, too, which nothing else has.
  const auto is_compared = [&](const view::ShownSeries& series) {
    return quantity_of(series) == subject_->quantity or
           (not beside.run and (series.role() == view::SeriesRole::predicted or
                                series.role() == view::SeriesRole::residual));
  };
  std::ranges::transform(
      beside.series->series | std::views::filter(is_compared),
      std::back_inserter(lines), [&](const view::ShownSeries& series) {
        ChartSeries line{
            .series = std::shared_ptr<const view::ShownSeries>{beside.series,
                                                               &series},
            .owner = beside.station,
            .color = series.color(),
            .label = to_qstring(view::series_label(series)),
            .starts_visible = series.visible(),
            .debut = std::nullopt,
            .line = layers_->line_style(beside.station)};
        return beside.run ? as_run_line(std::move(line), *layer) : line;
      });
}

std::vector<ChartSeries> ModelComparison::lines() const {
  std::vector<ChartSeries> lines;
  std::ranges::for_each(
      beside_, [&](const Beside& beside) { add_lines(beside, lines); });
  return lines;
}

// ---- The gauge's fetch ------------------------------------------------------

std::optional<view::StationRef> ModelComparison::found_without() const {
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
                       found_without().has_value());
}

void ModelComparison::refresh() {
  if (not can_refresh()) {
    return;
  }
  if (std::holds_alternative<NotAsked>(pair_.state())) {
    pairs_->forget_without();
  } else {
    pair_.refresh();
  }
}

void ModelComparison::cancel() { pair_.cancel(); }

}  // namespace mov::app
