// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/comparison_export.hpp"

#include <QObject>
#include <QString>
#include <QUrl>
#include <array>
#include <optional>
#include <ostream>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "mov/app/comparison_card.hpp"
#include "mov/app/file_saver.hpp"
#include "mov/app/run_statistics.hpp"
#include "mov/app/station_facts.hpp"
#include "mov/core/joined.hpp"
#include "mov/core/stop_token.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/io/skill_csv.hpp"
#include "mov/view/comparison.hpp"
#include "mov/view/export.hpp"
#include "mov/view/pairing.hpp"
#include "mov/view/series_display.hpp"
#include "mov/view/time_span.hpp"

namespace mov::app {

namespace {

[[nodiscard]] io::SkillStation station_of(const StationFacts& facts) {
  return {.source = facts.label.toStdString(),
          .id = facts.id.toStdString(),
          .name = facts.name == facts.id ? std::string{}
                                         : facts.name.toStdString()};
}

/// What the user did to a series, and stated of it. Empty for none.
[[nodiscard]] std::string changes_of(const view::ShownSeries* series) {
  if (series == nullptr) {
    return {};
  }
  const view::SeriesNote& note = series->note();
  return core::joined(std::array<std::string_view, 2>{note.moved, note.stated} |
                          std::views::filter([](std::string_view part) {
                            return not part.empty();
                          }),
                      "; ");
}

[[nodiscard]] io::SkillMeasures measures_of(const view::Compared& compared,
                                            std::string peak_withheld) {
  const view::TimeSpan time = view::time_compared(compared);
  return {.matched_times = compared.matched.values().size(),
          .first = time.first,
          .last = time.last,
          .skill = compared.skill,
          .peak = compared.peak,
          .peak_withheld = std::move(peak_withheld)};
}

[[nodiscard]] io::SkillRow row_of(const ComparisonCard::OnScreen& numbers,
                                  const ComparisonCard::OnScreen::Run& run) {
  const view::ShownSeries* const observed =
      view::observed_series(*numbers.at.gauge, run.series.against);
  const view::ShownSeries* const modeled =
      run.series.run != nullptr
          ? view::modeled_series(*run.series.run, numbers.at.quantity)
          : nullptr;
  return {.run = station_of(run.station),
          .run_changes = changes_of(modeled),
          .gauge = station_of(numbers.gauge),
          .gauge_changes = changes_of(observed),
          .compared_with =
              std::holds_alternative<view::PredictedTide>(run.series.against)
                  ? "predicted tide"
                  : "observed",
          .distance = run.distance,
          .quantity = numbers.at.quantity,
          .datum = observed != nullptr ? observed->series().meta().datum()
                                       : std::nullopt,
          .asked = numbers.within,
          .at_common_times = numbers.at_common_times,
          .measures = run.comparison
                          .transform([&run](const view::Compared& compared) {
                            return measures_of(compared,
                                               run.missing.toStdString());
                          })
                          .transform_error([&run](const view::NotCompared&) {
                            return run.missing.toStdString();
                          })};
}

}  // namespace

ComparisonExport::ComparisonExport(const Services& services, QObject* parent)
    : QObject{parent}, services_{services} {}

QUrl ComparisonExport::proposeStatistics() {
  const std::optional<ComparisonCard::OnScreen> numbers =
      services_.card.on_screen();
  if (not numbers) {
    return {};
  }
  const std::string gauge = numbers->gauge.name.toStdString();
  return services_.saver.propose(
      {.file_name = view::layer_file_name("statistics",
                                          {.name = gauge, .file = {}}, "csv"),
       .content = TextWriter{
           [rows = core::to_vector(
                numbers->runs |
                std::views::transform(
                    [&numbers](const ComparisonCard::OnScreen::Run& run) {
                      return row_of(*numbers, run);
                    }))](std::ostream& out, const core::StopToken& stop) {
             return io::write_skill_csv(out, rows, stop);
           }}});
}

}  // namespace mov::app
