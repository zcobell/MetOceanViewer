// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/comparison_card.hpp"

#include <QFuture>
#include <QLatin1Char>
#include <QLocale>
#include <QObject>
#include <QString>
#include <QStringList>
#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <ranges>
#include <span>
#include <utility>
#include <variant>
#include <vector>

#include "mov/app/chart.hpp"
#include "mov/app/chart_content.hpp"
#include "mov/app/comparison_models.hpp"
#include "mov/app/comparison_reason.hpp"
#include "mov/app/comparison_words.hpp"
#include "mov/app/data_state.hpp"
#include "mov/app/details.hpp"
#include "mov/app/display_task.hpp"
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

constexpr int measure_decimals = 3;

[[nodiscard]] const view::ProjectStationRef* run_of(
    const ComparisonSubject& subject,
    const std::optional<view::Pairing>& pairing) {
  return pairing ? std::get_if<view::ProjectStationRef>(&subject.station)
                 : nullptr;
}

[[nodiscard]] QString against_text(const view::ComparedWith& against) {
  return std::holds_alternative<view::PredictedTide>(against)
             ? QStringLiteral("against the predicted tide")
             : QString{};
}

void put(RunRow& row, const comparison_words::MeasureTexts& texts) {
  row.count = texts.count;
  row.bias = texts.bias;
  row.rmse = texts.rmse;
  row.r_squared = texts.r_squared;
  row.peak_known = texts.peak.has_value();
  if (texts.peak) {
    row.peak = texts.peak->height;
    row.peak_timing = texts.peak->timing;
  } else {
    row.peak = texts.peak.error();
  }
}

/// What a row says for its measures, or for its peak, where there are none.
[[nodiscard]] QString missing_in(const RunRow& row) {
  if (not row.reason.isEmpty()) {
    return row.reason;
  }
  return row.peak_known ? QString{} : row.peak;
}

/// A measure of "All measures" that is a number without a unit.
struct Ratio {
  QString name;
  QString meaning;
  std::optional<double> core::Skill::* value;
  /// It is defined for few quantities: no row of dashes.
  bool only_where_known;
};

[[nodiscard]] std::vector<Ratio> ratios() {
  return {
      {.name = QStringLiteral("R²"),
       .meaning = QStringLiteral("Squared correlation, 1 is best; not the "
                                 "R² of high-water marks"),
       .value = &core::Skill::r_squared,
       .only_where_known = false},
      {.name = QStringLiteral("Willmott index"),
       .meaning = QStringLiteral("Agreement from 0 to 1"),
       .value = &core::Skill::willmott,
       .only_where_known = false},
      {.name = QStringLiteral("Nash–Sutcliffe"),
       .meaning = QStringLiteral("1 is best; below 0, the average does better"),
       .value = &core::Skill::nash_sutcliffe,
       .only_where_known = false},
      {.name = QStringLiteral("Scatter index"),
       .meaning = QStringLiteral("RMSE over the average observed"),
       .value = &core::Skill::scatter_index,
       .only_where_known = true}};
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

/// A run's column of "All measures".
struct Column {
  /// Never null.
  const view::Compared* run;
  comparison_words::MeasureTexts texts;
};

[[nodiscard]] MeasureRow measure_row(
    QString name, QString meaning, std::span<const std::optional<Column>> runs,
    const std::function<MeasureText(const Column&)>& say) {
  const auto said = core::to_vector(
      runs | std::views::transform([&say](const std::optional<Column>& run) {
        return run.transform(say).value_or(MeasureText{});
      }));
  return {.name = std::move(name),
          .meaning = std::move(meaning),
          .values = to_list(said | std::views::transform(&MeasureText::text)),
          .known = to_list(said | std::views::transform(&MeasureText::known))};
}

/// "both runs", "all runs".
[[nodiscard]] QString all_of(std::size_t runs) {
  return runs == 2 ? QStringLiteral("both runs") : QStringLiteral("all runs");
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
                   &ComparisonCard::tell);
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
    const ComparisonSubject& subject) const {
  Table table{.gauge = subject.station,
              .gauge_is_shown = true,
              .series = nullptr,
              .quantity = subject.quantity,
              .runs = {}};
  const std::vector<Beside>& beside = comparison_->beside();
  const auto& pairing = comparison_->pairing();
  if (const auto* const run = run_of(subject, pairing)) {
    const auto* const paired =
        pairing ? std::get_if<view::Paired>(&*pairing) : nullptr;
    if (paired == nullptr or not comparison_->gauge_stands()) {
      return std::nullopt;
    }
    table.gauge = paired->station;
    table.gauge_is_shown = false;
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

std::optional<Reason> ComparisonCard::reason_without_table(
    const ComparisonSubject& subject) const {
  if (const auto* const run = run_of(subject, comparison_->pairing())) {
    return reason_without_gauge(comparison_->gauge(), *run, subject.quantity,
                                pairs_->inputs(), stations_);
  }
  return other_quantity(pairs_->inputs(), subject.station,
                        details_->seriesTitle());
}

std::vector<PairPicker::Run> ComparisonCard::runs_to_pair(
    const std::optional<ComparisonSubject>& subject) const {
  const auto named = [this](const view::ProjectStationRef& station) {
    return PairPicker::Run{.station = station,
                           .name = layer_name(station.layer)};
  };
  if (table_) {
    return core::to_vector(table_->runs | std::views::transform(&Run::station) |
                           std::views::transform(named));
  }
  const auto* const run =
      subject ? run_of(*subject, comparison_->pairing()) : nullptr;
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
  const std::optional<ComparisonSubject> compared = comparable();
  table_ = compared.and_then(
      [this](const ComparisonSubject& subject) { return table_of(subject); });
  reason_ =
      compared and not table_ ? reason_without_table(*compared) : std::nullopt;
  if (table_ and looked_at_ != table_->gauge) {
    looked_at_ = table_->gauge;
    same_times_ = false;
  }
  picker_.set_runs(runs_to_pair(compared),
                   compared.transform([](const ComparisonSubject& subject) {
                     return subject.quantity;
                   }));
  const Ready* const now = ready();
  const std::optional<Key> key =
      now != nullptr ? std::optional{key_now(*now)} : std::nullopt;
  // The whole time of a station without runs is Details' to know.
  const bool wanted = table_ or window_;
  if (numbers_ and (not wanted or numbers_->of != key)) {
    drop_on_pool(std::exchange(numbers_, std::nullopt));
  }
  if (const auto subject = subject_now(); key and subject) {
    ask(*key, *subject);
  } else {
    ++asked_;
    if (under_way_) {
      drop_on_pool(std::exchange(under_way_, std::nullopt));
    }
  }
  tell();
}

ComparisonCard::Key ComparisonCard::key_now(const Ready& shown) const {
  return {.shown = station_of(shown.arrival),
          .compared = table_.transform([](const Table& table) {
            return Key::AtGauge{
                .gauge = table.gauge,
                .quantity = table.quantity,
                .runs = core::to_vector(
                    table.runs | std::views::transform([](const Run& run) {
                      return std::pair{run.station, run.against};
                    }))};
          })};
}

std::optional<StatisticsSubject> ComparisonCard::subject_now() const {
  const Ready* const now = ready();
  const std::optional<core::TimeRange> within =
      now != nullptr and not window_ ? now->shown->chart().span() : window_;
  const bool all_here =
      not table_ or (table_->series != nullptr and
                     std::ranges::all_of(table_->runs, &Run::made));
  if (now == nullptr or not within or not all_here or
      (not table_ and not window_)) {
    return std::nullopt;
  }
  return StatisticsSubject{
      .shown = now->shown->shared(),
      .compared = table_.transform([](const Table& table) {
        return StatisticsSubject::AtGauge{
            .gauge = table.series,
            .quantity = table.quantity,
            .runs = core::to_vector(
                table.runs | std::views::transform([](const Run& run) {
                  return ComparedSeries{.run = run.series,
                                        .against = run.against};
                }))};
      }),
      .within = *within,
      .is_window = window_.has_value()};
}

bool ComparisonCard::is_settled() const {
  const std::optional<StatisticsSubject> wanted = subject_now();
  return wanted ? numbers_ and numbers_->subject == *wanted : not table_;
}

void ComparisonCard::ask(const Key& of, const StatisticsSubject& subject) {
  if (under_way_ == subject) {
    return;
  }
  const std::uint64_t number = ++asked_;
  if (under_way_) {
    drop_on_pool(std::exchange(under_way_, std::nullopt));
  }
  if (numbers_ and numbers_->subject == subject) {
    return;
  }
  under_way_ = subject;
  statistics_on_pool(subject).then(
      this,
      [this, number,
       made_of = Numbers{.of = of, .subject = subject, .result = Statistics{}}](
          QFuture<StatisticsResult> made) mutable {
        made_of.result = providers::take_finished(made);
        if (number != asked_) {
          drop_on_pool(std::move(made_of));  // others are wanted by now
          return;
        }
        under_way_.reset();
        if (auto before = std::exchange(numbers_, std::move(made_of))) {
          drop_on_pool(std::move(before));
        }
        tell();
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
}

void ComparisonCard::setSameTimes(bool same) {
  same_times_ = same;
  tell();
}

const ComparisonCard::Table& ComparisonCard::table() const {
  assert(table_.has_value());
  return *table_;
}

const ComparisonCard::Numbers& ComparisonCard::numbers() const {
  assert(numbers_.has_value());
  return *numbers_;
}

std::span<const view::Comparison> ComparisonCard::comparisons() const {
  if (not table_ or not numbers_ or not numbers_->result) {
    return {};
  }
  return same_times_ ? numbers_->result->at_same_times : numbers_->result->each;
}

std::ptrdiff_t ComparisonCard::measured_runs() const {
  if (not table_ or not numbers_ or not numbers_->result) {
    return 0;
  }
  return std::ranges::count_if(
      numbers_->result->each,
      [](const view::Comparison& run) { return run.has_value(); });
}

bool ComparisonCard::at_common_times() const {
  return same_times_ and measured_runs() > 1;
}

std::optional<ComparisonCard::OnScreen> ComparisonCard::on_screen() const {
  const std::span<const view::Comparison> all = comparisons();
  if (all.empty()) {
    return std::nullopt;
  }
  // Of the same runs as the table, though their series can be older.
  const StatisticsSubject& subject = numbers().subject;
  assert(subject.compared and subject.compared->runs.size() == all.size());
  const StatisticsSubject::AtGauge& at = *subject.compared;
  return OnScreen{
      .gauge = facts_of(stations_, table().gauge),
      .at = at,
      .within = subject.within,
      .at_common_times = at_common_times(),
      .runs = core::to_vector(std::views::iota(std::size_t{0}, all.size()) |
                              std::views::transform([&](std::size_t i) {
                                const Run& run = table().runs[i];
                                const RunRow row = row_of(i).first;
                                return OnScreen::Run{
                                    .station = facts_of(stations_, run.station),
                                    .distance = run.distance,
                                    .series = at.runs[i],
                                    .comparison = all[i],
                                    .missing = missing_in(row)};
                              }))};
}

bool ComparisonCard::of_a_window() const {
  return numbers_ and numbers_->subject.is_window;
}

const view::ShownSeries* ComparisonCard::observed_by(std::size_t run) const {
  return numbers()
      .subject.compared
      .transform([run](const StatisticsSubject::AtGauge& at) {
        return view::observed_series(*at.gauge, at.runs[run].against);
      })
      .value_or(nullptr);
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

comparison_words::MeasureTexts ComparisonCard::texts_of(
    std::size_t run, const view::Compared& compared) const {
  return comparison_words::measures(QLocale{}, compared,
                                    observed_by(run)->notation());
}

Reason ComparisonCard::reason_of_row(std::size_t run,
                                     const view::NotCompared& why) const {
  const Run& of = table().runs[run];
  const auto datum_of = [](const view::ShownSeries* series) {
    return series != nullptr ? series->series().meta().datum() : std::nullopt;
  };
  // Both datums as the numbers have them: the lines can be newer.
  const view::ShownSeries* const modeled =
      numbers()
          .subject.compared
          .transform([run](const StatisticsSubject::AtGauge& at) {
            const auto& series = at.runs[run].run;
            return series != nullptr
                       ? view::modeled_series(*series, at.quantity)
                       : nullptr;
          })
          .value_or(nullptr);
  return reason_of(why,
                   {.run = of.station,
                    .gauge = table().gauge,
                    .against = of.against,
                    .gauge_is_shown = table().gauge_is_shown,
                    .within = numbers().subject.within},
                   {.run = layer_name(of.station.layer),
                    .gauge = facts_of(stations_, table().gauge).name,
                    .run_datum = datum_of(modeled),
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
  if (not numbers_) {
    row.waiting = true;
    return {std::move(row), WayOut{}};
  }
  if (not numbers().result) {
    row.reason = comparison_words::no_measures(numbers().result.error());
    return {std::move(row), WayOut{}};
  }
  const view::Comparison& compared = comparisons()[run];
  if (compared) {
    put(row, texts_of(run, *compared));
    return {std::move(row), WayOut{}};
  }
  Reason why = reason_of_row(run, compared.error());
  row.reason = std::move(why.text);
  row.way_out = button_text(why.way_out, stations_);
  return {std::move(row), std::move(why.way_out)};
}

std::vector<MeasureRow> ComparisonCard::measure_rows() const {
  const std::span<const view::Comparison> all = comparisons();
  if (all.empty()) {
    return {};
  }
  const auto runs = core::to_vector(
      std::views::iota(std::size_t{0}, all.size()) |
      std::views::transform([&](std::size_t run) {
        const view::Comparison& compared = all[run];
        return compared
                   ? std::optional{Column{.run = &*compared,
                                          .texts = texts_of(run, *compared)}}
                   : std::nullopt;
      }));
  const QLocale locale;
  std::vector<MeasureRow> rows{
      measure_row(
          QStringLiteral("Matched times"),
          QStringLiteral("Observations with a model value at their time"), runs,
          [](const Column& c) { return measured(c.texts.count); }),
      measure_row(QStringLiteral("Bias"),
                  QStringLiteral("Average of model − observed"), runs,
                  [](const Column& c) { return measured(c.texts.bias); }),
      measure_row(QStringLiteral("RMSE"),
                  QStringLiteral("Typical size of the error"), runs,
                  [](const Column& c) { return measured(c.texts.rmse); })};
  std::ranges::for_each(ratios(), [&](const Ratio& ratio) {
    MeasureRow row =
        measure_row(ratio.name, ratio.meaning, runs, [&](const Column& c) {
          return (c.run->skill.*ratio.value)
              .transform([&](double value) {
                return measured(
                    comparison_words::ratio(locale, value, measure_decimals));
              })
              .value_or(MeasureText{});
        });
    if (not ratio.only_where_known or row.known.contains(true)) {
      rows.push_back(std::move(row));
    }
  });
  const auto of_peak = [](QString comparison_words::PeakNumbers::* part) {
    return [part](const Column& c) {
      return c.texts.peak
                 ? measured((*c.texts.peak).*part)
                 : MeasureText{.text = c.texts.peak.error(), .known = false};
    };
  };
  const bool lowest = core::peak_is_lowest(table().quantity);
  rows.push_back(
      measure_row(QStringLiteral("Peak height"),
                  lowest ? QStringLiteral("Lowest model − lowest observed")
                         : QStringLiteral("Highest model − highest observed"),
                  runs, of_peak(&comparison_words::PeakNumbers::height)));
  rows.push_back(
      measure_row(QStringLiteral("Peak time"),
                  QStringLiteral("Within %1 of the observed peak")
                      .arg(comparison_words::duration(core::peak_reach)),
                  runs, of_peak(&comparison_words::PeakNumbers::timing)));
  rows.push_back(measure_row(
      QStringLiteral("Time compared"), QStringLiteral("Where both have values"),
      runs, [&](const Column& c) {
        return measured(comparison_words::days(view::time_compared(*c.run),
                                               times(), Years::left_out));
      }));
  return rows;
}

std::vector<StatText> ComparisonCard::highest_texts() const {
  if (comparisons().empty()) {
    return {};
  }
  const auto& compared = numbers().subject.compared;
  assert(compared.has_value());
  const std::vector<view::ShownSeries>& series = compared->gauge->series;
  const comparison_words::Times in = times();
  return core::filter_map(
      numbers().result->gauge_tiles,
      [&](const view::StatTile& tile) -> std::optional<StatText> {
        return comparison_words::label_of_highest(
                   tile.kind, series[tile.series].role(), table().quantity)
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

QString ComparisonCard::range_text(const core::TimeRange& range) const {
  const comparison_words::Times in = times();
  const QLocale locale;
  return QStringLiteral("%1 – %2").arg(
      time_text(locale, range.begin(), in.zone, in.now),
      time_text(locale, range.end(), in.zone, in.now));
}

QString ComparisonCard::time_text_now() const {
  const bool together = at_common_times();
  const QString times = together ? QStringLiteral("at the times that %1 have")
                                       .arg(all_of(table().runs.size()))
                                 : QString{};
  if (not of_a_window()) {
    return together ? times.sliced(0, 1).toUpper() + times.sliced(1) : times;
  }
  if (not table_ and not numbers().result) {
    // The tiles are of the whole time then.
    return comparison_words::no_measures(numbers().result.error());
  }
  const QString window = QStringLiteral("In the window: %1")
                             .arg(range_text(numbers().subject.within));
  return together ? QStringLiteral("%1, %2").arg(window, times) : window;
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
    parts << (of_a_window() ? range_text(numbers().subject.within)
                            : days_text(numbers().subject.within,
                                        display_->time_zone(), Years::named));
  }
  return parts.join(QStringLiteral(" · "));
}

ComparisonCard::Said ComparisonCard::said_now() const {
  Said said{.table = table_.has_value(),
            .time = time_text_now(),
            .window_tiles = of_a_window() and numbers().result.has_value(),
            .of_window = of_window_,
            .same_times = same_times_};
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
  if (measured_runs() > 1) {
    said.same_times_text =
        QStringLiteral("Same times for %1").arg(all_of(table().runs.size()));
  }
  return said;
}

void ComparisonCard::tell() {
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
                return in_a_line(tile) + QLatin1Char('.');
              }));
  details << said.note;
  details.removeAll(QString{});
  said.details = details.join(QLatin1Char(' '));
  // Before tiles() is told to be them; after that nobody sees them.
  if (said.window_tiles) {
    const comparison_words::Times in = times();
    window_tiles_.set(
        stat_texts(numbers().result->tiles, numbers().subject.shown->series,
                   in.zone, in.now),
        details_->stats_recolored());
  }
  ways_ = std::move(ways);
  runs_.set(std::move(rows));
  measures_.set(measure_rows());
  highest_.set(std::move(highest));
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
            const std::optional<ComparisonSubject> subject = comparable();
            const auto* const run =
                subject ? run_of(*subject, comparison_->pairing()) : nullptr;
            if (run != nullptr) {
              pairs_->pair_with(*run, nearest.station);
            }
          },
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
