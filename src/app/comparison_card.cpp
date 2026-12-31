// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/comparison_card.hpp"

#include <QFuture>
#include <QLocale>
#include <QObject>
#include <QString>
#include <QStringList>
#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iterator>
#include <optional>
#include <ranges>
#include <span>
#include <utility>
#include <variant>
#include <vector>

#include "mov/app/chart.hpp"
#include "mov/app/chart_content.hpp"
#include "mov/app/chart_words.hpp"
#include "mov/app/comparison_models.hpp"
#include "mov/app/comparison_reason.hpp"
#include "mov/app/comparison_words.hpp"
#include "mov/app/data_state.hpp"
#include "mov/app/details.hpp"
#include "mov/app/displayed.hpp"
#include "mov/app/model_comparison.hpp"
#include "mov/app/pair_picker.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/query.hpp"
#include "mov/app/range_field.hpp"
#include "mov/app/run_pairs.hpp"
#include "mov/app/run_statistics.hpp"
#include "mov/app/station_facts.hpp"
#include "mov/app/to_list.hpp"
#include "mov/app/to_qstring.hpp"
#include "mov/core/filter_map.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/skill.hpp"
#include "mov/core/time.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/providers/take_finished.hpp"
#include "mov/view/comparison.hpp"
#include "mov/view/pairing.hpp"
#include "mov/view/series_display.hpp"
#include "mov/view/station_ref.hpp"
#include "mov/view/value_axis.hpp"
#include "mov/view/viewport.hpp"

namespace mov::app {

namespace {

constexpr int table_decimals = 2;
constexpr int measure_decimals = 3;

[[nodiscard]] const view::ProjectStationRef* run_of(
    const ComparisonSubject& shown,
    const std::optional<view::Pairing>& pairing) {
  return pairing ? std::get_if<view::ProjectStationRef>(&shown.station)
                 : nullptr;
}

[[nodiscard]] QString against_text(const view::ComparedWith& against) {
  return std::holds_alternative<view::PredictedTide>(against)
             ? QStringLiteral("against the predicted tide")
             : QString{};
}

/// A tile of the gauge's highest value observed or predicted: of the air
/// pressure the lowest. nullopt for any other tile.
[[nodiscard]] std::optional<QString> label_of_highest(view::TileKind kind,
                                                      view::SeriesRole role,
                                                      bool lowest) {
  const bool is_highest =
      kind == view::TileKind::peak_observed or
      kind == (lowest ? view::TileKind::lowest : view::TileKind::highest);
  if (kind == view::TileKind::peak_predicted or
      (is_highest and role == view::SeriesRole::predicted)) {
    return QStringLiteral("Predicted");
  }
  if (not is_highest) {
    return std::nullopt;
  }
  return lowest ? QStringLiteral("Lowest observed")
                : QStringLiteral("Highest observed");
}

/// A measure of "All measures" that is a number without a unit.
struct Ratio {
  QString name;
  QString meaning;
  std::optional<double> core::Skill::* value;
};

[[nodiscard]] std::vector<Ratio> ratios() {
  return {
      {.name = QStringLiteral("R²"),
       .meaning = QStringLiteral("Squared correlation, 1 is best; not the "
                                 "R² of high-water marks"),
       .value = &core::Skill::r_squared},
      {.name = QStringLiteral("Willmott index"),
       .meaning = QStringLiteral("Agreement from 0 to 1"),
       .value = &core::Skill::willmott},
      {.name = QStringLiteral("Nash–Sutcliffe"),
       .meaning = QStringLiteral("1 is best; below 0, the average does better"),
       .value = &core::Skill::nash_sutcliffe},
      {.name = QStringLiteral("Scatter index"),
       .meaning = QStringLiteral("RMSE over the average observed"),
       .value = &core::Skill::scatter_index}};
}

/// What a row of "All measures" has for a run.
struct MeasureText {
  QString text = QStringLiteral("—");
  /// It is the measure, and not a word for why there is none.
  bool known = false;
};

[[nodiscard]] MeasureText measured(QString text) {
  return {.text = std::move(text), .known = true};
}

[[nodiscard]] bool peak_known(const view::Compared& run) {
  return std::holds_alternative<core::PeakDifference>(run.peak);
}

[[nodiscard]] MeasureRow measure_row(
    QString name, QString meaning,
    std::span<const std::optional<view::Compared>> runs,
    const std::function<MeasureText(std::size_t, const view::Compared&)>& say) {
  MeasureRow row{.name = std::move(name),
                 .meaning = std::move(meaning),
                 .values = {},
                 .known = {}};
  std::ranges::for_each(
      std::views::iota(std::size_t{0}, runs.size()), [&](std::size_t i) {
        const MeasureText text =
            runs[i]
                .transform([&](const view::Compared& c) { return say(i, c); })
                .value_or(MeasureText{});
        row.values.push_back(text.text);
        row.known.push_back(text.known);
      });
  return row;
}

}  // namespace

ComparisonCard::ComparisonCard(Sources sources, const Clock& clock,
                               TimerSource& timers, QObject* parent)
    : QObject{parent},
      details_{&sources.details},
      comparison_{&sources.comparison},
      pairs_{&sources.pairs},
      query_{&sources.query},
      display_{&sources.display},
      stations_{sources.stations},
      clock_{&clock},
      settled_{timers.make_timer([this] {
        take_window();
        update();
      })},
      picker_{sources.pairs, sources.stations} {
  Chart* const chart = details_->chart();
  QObject::connect(details_, &Details::stateChanged, this,
                   &ComparisonCard::update);
  QObject::connect(comparison_, &ModelComparison::stateChanged, this,
                   &ComparisonCard::update);
  QObject::connect(comparison_, &ModelComparison::linesChanged, this,
                   &ComparisonCard::update);
  QObject::connect(pairs_, &RunPairs::changed, this, &ComparisonCard::update);
  QObject::connect(&stations_.projects, &ProjectLayerListModel::layersChanged,
                   this, &ComparisonCard::update);
  QObject::connect(chart, &Chart::contentChanged, this, [this] {
    take_window();
    update();
  });
  QObject::connect(chart, &Chart::visibilityChanged, this,
                   &ComparisonCard::show);
  QObject::connect(chart, &Chart::viewportChanged, this, [this] {
    if (of_window_) {
      settled_->start(settle_time);
    }
  });
  update();
}

ComparisonCard::~ComparisonCard() = default;

// ---- What is compared -------------------------------------------------------

const Ready* ComparisonCard::ready() const {
  return std::get_if<Ready>(&details_->state());
}

std::optional<ComparisonSubject> ComparisonCard::comparable() const {
  const Ready* const now = ready();
  return now != nullptr ? comparison_subject(now->arrival, *now->shown)
                        : std::nullopt;
}

std::optional<ComparisonCard::Table> ComparisonCard::table_of(
    const ComparisonSubject& shown) const {
  Table table{.gauge = shown.station,
              .series = nullptr,
              .quantity = shown.quantity,
              .runs = {}};
  const std::vector<Beside>& beside = comparison_->beside();
  const auto& pairing = comparison_->pairing();
  if (const auto* const run = run_of(shown, pairing)) {
    const auto* const paired =
        pairing ? std::get_if<view::Paired>(&*pairing) : nullptr;
    const GaugeStatus& status = comparison_->gauge();
    const bool stands = std::holds_alternative<GaugeShown>(status) or
                        std::holds_alternative<GaugeAwaited>(status) or
                        std::holds_alternative<GaugeInMemory>(status);
    if (paired == nullptr or not stands) {
      return std::nullopt;
    }
    table.gauge = paired->station;
    const auto gauge =
        std::ranges::find_if(beside, [paired](const Beside& other) {
          return station_of(other) == paired->station;
        });
    if (gauge != beside.end() and gauge->landed) {
      table.series = gauge->series;
    }
    table.runs.push_back({.station = *run,
                          .against = paired->against,
                          .distance = paired->distance,
                          .series = ready()->shown->shared(),
                          .made = true});
  } else {
    table.series = ready()->shown->shared();
  }
  std::ranges::for_each(beside, [&table](const Beside& other) {
    if (const auto* const run = std::get_if<RunLine>(&other.who)) {
      table.runs.push_back({.station = run->station,
                            .against = run->against,
                            .distance = run->distance,
                            .series = other.landed ? other.series : nullptr,
                            .made = other.landed});
    }
  });
  return table.runs.empty() ? std::nullopt : std::optional{std::move(table)};
}

Reason ComparisonCard::reason_without_gauge(
    const ComparisonSubject& shown) const {
  const auto& run = *run_of(shown, comparison_->pairing());
  const auto told = [this](WayOut way) {
    return Reason{.text = details_->comparisonNote(),
                  .way_out = std::move(way)};
  };
  return std::visit(
      core::Overloaded{
          [&](const NothingToCompare&) {
            return Reason{.text = QStringLiteral(
                              "This station is compared with no gauge."),
                          .way_out = ChoosePair{}};
          },
          [&](const NoGaugeNear&) {
            return no_gauge_near(pairs_->inputs(), run, shown.quantity,
                                 stations_);
          },
          [&](const ChosenGaugeGone&) { return told(ChoosePair{}); },
          [&](const GaugeWithoutData&) { return told(ChoosePair{}); },
          [&](const GaugeOfAnotherTime&) { return told(ChoosePair{}); },
          [&](const GaugeUnanswered&) { return told(TryAgain{}); },
          [&](const auto&) { return told({}); }},
      comparison_->gauge());
}

std::optional<Reason> ComparisonCard::reason_without_table(
    const ComparisonSubject& shown) const {
  if (run_of(shown, comparison_->pairing()) != nullptr) {
    return reason_without_gauge(shown);
  }
  return other_quantity(pairs_->inputs(), shown.station,
                        details_->seriesTitle());
}

std::vector<PairPicker::Run> ComparisonCard::runs_to_pair(
    const std::optional<ComparisonSubject>& shown) const {
  const auto named = [this](const view::ProjectStationRef& station) {
    return PairPicker::Run{.station = station,
                           .name = layer_name(station.layer)};
  };
  if (table_) {
    return core::to_vector(table_->runs | std::views::transform(&Run::station) |
                           std::views::transform(named));
  }
  const auto* const run =
      shown ? run_of(*shown, comparison_->pairing()) : nullptr;
  return run != nullptr ? std::vector{named(*run)}
                        : std::vector<PairPicker::Run>{};
}

// ---- The statistics ---------------------------------------------------------

void ComparisonCard::update() {
  if (updating_) {
    again_ = true;
    return;
  }
  updating_ = true;
  // A loop: a slot of what is told below can have changed what it is made of.
  do {
    again_ = false;
    work_out();
  } while (again_);
  updating_ = false;
}

void ComparisonCard::work_out() {
  const std::optional<ComparisonSubject> shown = comparable();
  table_ = shown.and_then(
      [this](const ComparisonSubject& subject) { return table_of(subject); });
  reason_ = shown and not table_ ? reason_without_table(*shown) : std::nullopt;
  picker_.set_runs(runs_to_pair(shown),
                   shown.transform([](const ComparisonSubject& subject) {
                     return subject.quantity;
                   }));
  const Ready* const now = ready();
  const std::optional<Key> key =
      now != nullptr ? std::optional{key_now(*now)} : std::nullopt;
  if (shown_ and shown_->of != key) {
    shown_.reset();
  }
  if (const auto subject = subject_now(); key and subject) {
    ask(*key, *subject);
  } else {
    ++asked_;
    under_way_.reset();
  }
  show();
}

ComparisonCard::Key ComparisonCard::key_now(const Ready& shown) const {
  Key key{.shown = station_of(shown.arrival),
          .gauge = std::nullopt,
          .quantity = core::Quantity::water_level,
          .runs = {}};
  if (table_) {
    key.gauge = table_->gauge;
    key.quantity = table_->quantity;
    key.runs = core::to_vector(table_->runs |
                               std::views::transform([](const Run& run) {
                                 return std::pair{run.station, run.against};
                               }));
  }
  return key;
}

std::optional<StatisticsSubject> ComparisonCard::subject_now() const {
  const Ready* const now = ready();
  const std::optional<core::TimeRange> within =
      now != nullptr and not window_ ? now->shown->chart().span() : window_;
  const bool all_here =
      not table_ or (table_->series != nullptr and
                     std::ranges::all_of(table_->runs, &Run::made));
  // The whole time's tiles are Details'.
  if (now == nullptr or not within or not all_here or
      (not table_ and not window_)) {
    return std::nullopt;
  }
  StatisticsSubject subject{.shown = now->shown->shared(),
                            .gauge = nullptr,
                            .quantity = core::Quantity::water_level,
                            .runs = {},
                            .within = *within};
  if (table_) {
    subject.gauge = table_->series;
    subject.quantity = table_->quantity;
    subject.runs = core::to_vector(
        table_->runs | std::views::transform([](const Run& run) {
          return ComparedSeries{.run = run.series, .against = run.against};
        }));
  }
  return subject;
}

void ComparisonCard::ask(const Key& of, const StatisticsSubject& subject) {
  if (under_way_ == subject) {
    return;
  }
  const std::uint64_t number = ++asked_;
  if (shown_ and shown_->subject == subject) {
    under_way_.reset();
    return;
  }
  under_way_ = subject;
  statistics_on_pool(subject).then(
      this, [this, number, of, subject](QFuture<StatisticsResult> made) {
        StatisticsResult result = providers::take_finished(made);
        if (number != asked_) {
          return;  // others are wanted by now
        }
        under_way_.reset();
        shown_ =
            Shown{.of = of, .subject = subject, .result = std::move(result)};
        show();
      });
}

void ComparisonCard::take_window() {
  settled_->stop();
  const std::optional<view::Viewport>& viewport = details_->chart()->viewport();
  window_ = of_window_ and viewport and not viewport->at_full_span()
                ? std::optional{viewport->window()}
                : std::nullopt;
}

void ComparisonCard::setOfWindow(bool window) {
  if (std::exchange(of_window_, window) == window) {
    return;
  }
  take_window();
  update();
  Q_EMIT changed();
}

void ComparisonCard::setSameTimes(bool same) {
  if (std::exchange(same_times_, same) == same) {
    return;
  }
  show();
  Q_EMIT changed();
}

const ComparisonCard::Table& ComparisonCard::table() const {
  assert(table_.has_value());
  return *table_;
}

const ComparisonCard::Shown& ComparisonCard::numbers() const {
  assert(shown_.has_value());
  return *shown_;
}

std::span<const view::Comparison> ComparisonCard::comparisons() const {
  if (not table_ or not shown_ or not shown_->result) {
    return {};
  }
  return same_times_ ? shown_->result->at_same_times : shown_->result->each;
}

const view::ShownSeries* ComparisonCard::observed_by(std::size_t run) const {
  const StatisticsSubject& subject = numbers().subject;
  return view::observed_series(*subject.gauge, subject.runs[run].against);
}

// ---- What is said -----------------------------------------------------------

comparison_words::Times ComparisonCard::times() const {
  return {.zone = display_->time_zone(), .now = clock_->now()};
}

QString ComparisonCard::layer_name(view::LayerId layer) const {
  const ProjectLayer* const found = stations_.projects.find(layer);
  return found != nullptr ? found->name : QString{};
}

int ComparisonCard::line_of(const Run& run) const {
  const std::span<const ChartSeries> series =
      details_->chart()->content().series();
  const auto line =
      std::ranges::find_if(series, [&](const ChartSeries& candidate) {
        return candidate.owner == view::StationRef{run.station} and
               candidate.series->series().meta().quantity() == table().quantity;
      });
  return line != series.end() ? static_cast<int>(line - series.begin()) : -1;
}

void ComparisonCard::put_measures(RunRow& row, std::size_t run,
                                  const view::Compared& compared) const {
  const QLocale locale;
  const core::Skill& skill = compared.skill;
  const view::LabelNotation notation = observed_by(run)->notation();
  const comparison_words::PeakText peak =
      comparison_words::peak(locale, compared, notation);
  row.count =
      locale.toString(static_cast<qlonglong>(compared.matched.values().size()));
  row.bias = comparison_words::signed_quantity(locale, skill.bias, notation,
                                               skill.unit);
  row.rmse = chart_words::quantity(locale, skill.rmse, notation, skill.unit);
  row.r_squared =
      comparison_words::ratio(locale, skill.r_squared, table_decimals);
  row.peak = peak.height;
  row.peak_timing = peak.timing;
  row.peak_known = peak_known(compared);
}

Reason ComparisonCard::reason_of_row(std::size_t run,
                                     const view::NotCompared& why) const {
  const Run& of = table().runs[run];
  const StatisticsSubject& subject = numbers().subject;
  const auto datum_of = [](const view::ShownSeries* series) {
    return series != nullptr ? series->series().meta().datum() : std::nullopt;
  };
  const auto& modeled = subject.runs[run].run;
  return reason_of(
      why,
      {.run = of.station,
       .gauge = table().gauge,
       .against = of.against,
       .gauge_is_shown = station_of(ready()->arrival) == table().gauge,
       .within = subject.within},
      {.run = layer_name(of.station.layer),
       .gauge = facts_of(stations_, table().gauge).name,
       .run_datum = modeled != nullptr ? datum_of(view::modeled_series(
                                             *modeled, table().quantity))
                                       : std::nullopt,
       .gauge_datum = datum_of(observed_by(run))},
      pairs_->inputs(), times());
}

std::pair<RunRow, WayOut> ComparisonCard::row_of(std::size_t run) const {
  const Run& of = table().runs[run];
  const ProjectLayer* const layer = stations_.projects.find(of.station.layer);
  const std::optional<RunLook> look =
      layer != nullptr ? look_of(*layer) : std::nullopt;
  const int line = line_of(of);
  RunRow row{
      .name = look ? look->name : QString{},
      .color = look ? look->color : ChartColor{},
      .pattern = view::pattern_of(look ? look->line : view::LineStyle::solid),
      .line = line,
      .line_shown =
          line >= 0 and
          details_->chart()->visibility()[static_cast<std::size_t>(line)],
      .against = against_text(of.against)};
  if (not shown_) {
    row.waiting = true;
    return {std::move(row), WayOut{}};
  }
  if (not numbers().result) {
    row.reason = QStringLiteral("There was too little memory for the numbers.");
    return {std::move(row), WayOut{}};
  }
  const view::Comparison& compared = comparisons()[run];
  if (compared) {
    put_measures(row, run, *compared);
    return {std::move(row), WayOut{}};
  }
  Reason why = reason_of_row(run, compared.error());
  row.reason = std::move(why.text);
  row.way_out = button_text(why.way_out, stations_);
  return {std::move(row), std::move(why.way_out)};
}

std::vector<MeasureRow> ComparisonCard::measure_rows() const {
  const auto runs = core::to_vector(
      comparisons() | std::views::transform([](const view::Comparison& run) {
        return run ? std::optional{*run} : std::nullopt;
      }));
  if (runs.empty()) {
    return {};
  }
  const QLocale locale;
  const auto notation = [this](std::size_t run) {
    return observed_by(run)->notation();
  };
  const auto peak = [&](std::size_t run, const view::Compared& c) {
    return comparison_words::peak(locale, c, notation(run));
  };
  std::vector<MeasureRow> rows{
      measure_row(
          QStringLiteral("Matched times"),
          QStringLiteral("Observations with a model value at their time"), runs,
          [&](std::size_t, const view::Compared& c) {
            return measured(locale.toString(
                static_cast<qlonglong>(c.matched.values().size())));
          }),
      measure_row(QStringLiteral("Bias"),
                  QStringLiteral("Average of model − observed"), runs,
                  [&](std::size_t run, const view::Compared& c) {
                    return measured(comparison_words::signed_quantity(
                        locale, c.skill.bias, notation(run), c.skill.unit));
                  }),
      measure_row(QStringLiteral("RMSE"),
                  QStringLiteral("Typical size of the error"), runs,
                  [&](std::size_t run, const view::Compared& c) {
                    return measured(chart_words::quantity(
                        locale, c.skill.rmse, notation(run), c.skill.unit));
                  })};
  std::ranges::for_each(ratios(), [&](const Ratio& ratio) {
    MeasureRow row =
        measure_row(ratio.name, ratio.meaning, runs,
                    [&](std::size_t, const view::Compared& c) {
                      return (c.skill.*ratio.value)
                          .transform([&](double value) {
                            return measured(comparison_words::ratio(
                                locale, value, measure_decimals));
                          })
                          .value_or(MeasureText{});
                    });
    // The scatter index is defined for few quantities: no row of dashes.
    if (ratio.value != &core::Skill::scatter_index or
        row.known.contains(true)) {
      rows.push_back(std::move(row));
    }
  });
  const bool lowest = core::peak_is_lowest(table().quantity);
  rows.push_back(measure_row(
      QStringLiteral("Peak height"),
      lowest ? QStringLiteral("Lowest model − lowest observed")
             : QStringLiteral("Highest model − highest observed"),
      runs, [&](std::size_t run, const view::Compared& c) {
        return MeasureText{.text = peak(run, c).height, .known = peak_known(c)};
      }));
  rows.push_back(measure_row(
      QStringLiteral("Peak time"),
      QStringLiteral("Within 6 hours of the observed peak"), runs,
      [&](std::size_t run, const view::Compared& c) {
        const comparison_words::PeakText said = peak(run, c);
        return peak_known(c) ? measured(said.timing)
                             : MeasureText{.text = said.height, .known = false};
      }));
  rows.push_back(measure_row(
      QStringLiteral("Time compared"), QStringLiteral("Where both have values"),
      runs, [&](std::size_t, const view::Compared& c) {
        return measured(comparison_words::days(view::time_compared(c), times(),
                                               Years::left_out));
      }));
  return rows;
}

std::vector<StatText> ComparisonCard::highest_texts() const {
  if (comparisons().empty()) {
    return {};
  }
  const std::vector<view::ShownSeries>& series =
      numbers().subject.gauge->series;
  const bool lowest = core::peak_is_lowest(table().quantity);
  const comparison_words::Times in = times();
  return core::filter_map(
      numbers().result->gauge_tiles,
      [&](const view::StatTile& tile) -> std::optional<StatText> {
        return label_of_highest(tile.kind, series[tile.series].role(), lowest)
            .transform([&](const QString& label) {
              StatText text =
                  stat_texts(std::span{&tile, 1}, series, in.zone, in.now)
                      .front();
              text.label = label;
              return text;
            });
      });
}

QString ComparisonCard::note_text() const {
  const std::span<const view::Comparison> all = comparisons();
  const auto peaks = core::filter_map(
      std::views::iota(std::size_t{0}, all.size()),
      [&](std::size_t i) -> std::optional<comparison_words::PeakOf> {
        return all[i] ? std::optional{comparison_words::PeakOf{
                            .run = layer_name(table().runs[i].station.layer),
                            .peak = all[i]->peak,
                            .unit = all[i]->skill.unit}}
                      : std::nullopt;
      });
  if (peaks.empty()) {
    return {};
  }
  const auto measured = std::ranges::find_if(
      all, [](const view::Comparison& run) { return run.has_value(); });
  return comparison_words::note(
      QLocale{}, peaks,
      observed_by(static_cast<std::size_t>(measured - all.begin()))->notation(),
      core::peak_is_lowest(table().quantity), times());
}

QString ComparisonCard::window_text(const core::TimeRange& window) const {
  const comparison_words::Times in = times();
  const QLocale locale;
  return QStringLiteral("%1 – %2").arg(
      time_text(locale, window.begin(), in.zone, in.now),
      time_text(locale, window.end(), in.zone, in.now));
}

QString ComparisonCard::subtitle_text() const {
  const StationFacts gauge = facts_of(stations_, table().gauge);
  QStringList parts{gauge.name == gauge.id
                        ? gauge.name
                        : QStringLiteral("%1 %2").arg(gauge.name, gauge.id)};
  if (not comparisons().empty()) {
    if (const view::ShownSeries* const observed = observed_by(0)) {
      parts << to_qstring(view::unit_line(observed->series().meta()));
    }
    parts << (window_ ? window_text(*window_)
                      : days_text(numbers().subject.within,
                                  display_->time_zone(), Years::named));
  }
  return parts.join(QStringLiteral(" · "));
}

ComparisonCard::Said ComparisonCard::said_now() const {
  Said said{.table = table_.has_value()};
  if (window_) {
    said.window = window_text(*window_);
  }
  if (reason_) {
    said.reason = reason_->text;
    said.way_out = button_text(reason_->way_out, stations_);
  }
  if (not table_) {
    said.pair =
        picker_.run() >= 0 ? QStringLiteral("Choose a gauge") : QString{};
    return said;
  }
  said.lines = to_list(
      table().runs |
      std::views::transform([this](const Run& r) { return line_of(r); }) |
      std::views::filter([](int line) { return line >= 0; }));
  const auto distances =
      core::to_vector(table().runs | std::views::transform(&Run::distance));
  const view::ShownSeries* const observed =
      table().series != nullptr
          ? view::observed_series(*table().series, table().runs.front().against)
          : nullptr;
  said.pair = comparison_words::where(
      QLocale{}, distances,
      observed != nullptr ? observed->series().meta().datum() : std::nullopt);
  said.gauge = facts_of(stations_, table().gauge).name;
  said.note = note_text();
  said.subtitle = subtitle_text();
  said.several_measured =
      std::ranges::count_if(comparisons(), [](const view::Comparison& run) {
        return run.has_value();
      }) > 1;
  return said;
}

void ComparisonCard::show() {
  std::vector<RunRow> rows;
  std::vector<WayOut> ways;
  std::ranges::for_each(
      std::views::iota(std::size_t{0}, table_ ? table().runs.size() : 0),
      [&](std::size_t run) {
        auto [row, way] = row_of(run);
        rows.push_back(std::move(row));
        ways.push_back(std::move(way));
      });
  std::vector<StatText> highest = highest_texts();
  Said said = said_now();
  QStringList details =
      to_list(highest | std::views::transform([](const StatText& tile) {
                return QStringLiteral("%1 %2 %3.")
                    .arg(tile.label, tile.value, tile.when);
              }));
  details << said.note;
  details.removeAll(QString{});
  said.details = details.join(QLatin1Char(' '));
  std::vector<StatText> tiles;
  if (window_ and shown_ and numbers().result) {
    const comparison_words::Times in = times();
    tiles = stat_texts(numbers().result->tiles, numbers().subject.shown->series,
                       in.zone, in.now);
  }
  ways_ = std::move(ways);
  runs_.set(std::move(rows));
  measures_.set(measure_rows());
  highest_.set(std::move(highest));
  window_tiles_.set(std::move(tiles));
  if (said != said_) {
    said_ = std::move(said);
    Q_EMIT changed();
  }
}

// ---- What the buttons do ----------------------------------------------------

void ComparisonCard::takeWayOut(int run) {
  if (run >= 0 and std::cmp_less(run, ways_.size())) {
    // By value: what it does makes other rows.
    take(WayOut{ways_[static_cast<std::size_t>(run)]});
  } else if (run == -1 and reason_) {
    take(WayOut{reason_->way_out});
  }
}

void ComparisonCard::take(const WayOut& way) {
  std::visit(
      core::Overloaded{
          [](std::monostate) {},
          [this](const PairNearest& nearest) {
            const std::optional<ComparisonSubject> shown = comparable();
            const auto* const run =
                shown ? run_of(*shown, comparison_->pairing()) : nullptr;
            if (run != nullptr) {
              pairs_->pair_with(*run, nearest.station);
            }
          },
          [this](ChoosePair) { Q_EMIT pairsRequested(); },
          [this](StateUnits state) { Q_EMIT unitsRequested(state.layer); },
          [this](ShiftRun shift) { Q_EMIT shiftRequested(shift.layer); },
          [this](ShowOnDatum on) { query_->show_on(on.datum); },
          [this](const ShowCompared& show) {
            query_->show_compared(show.what);
          },
          [this](const ShowTime& at) {
            query_->setCustomRange(at.time.begin().time_since_epoch().count(),
                                   at.time.end().time_since_epoch().count());
          },
          [this](TryAgain) { details_->refresh(); }},
      way);
}

}  // namespace mov::app
