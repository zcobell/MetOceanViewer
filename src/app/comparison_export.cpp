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
#include "mov/app/skill_row.hpp"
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

[[nodiscard]] io::SkillRow row_of(const ComparisonCard::OnScreen& numbers,
                                  const ComparisonCard::OnScreen::Run& run) {
  const view::ShownSeries* const observed =
      view::observed_series(*numbers.at.gauge, run.series.against);
  const view::ShownSeries* const modeled =
      run.series.run != nullptr
          ? view::modeled_series(*run.series.run, numbers.at.quantity)
          : nullptr;
  return {.run = skill_station(run.station),
          .run_changes = changes_of(modeled),
          .gauge = skill_station(numbers.gauge),
          .gauge_changes = changes_of(observed),
          .compared_with = skill_reference(run.series.against),
          .distance = run.distance,
          .quantity = numbers.at.quantity,
          .datum = observed != nullptr ? observed->series().meta().datum()
                                       : std::nullopt,
          .asked = numbers.within,
          .at_common_times = numbers.at_common_times,
          .measures = run.comparison
                          .transform([&run](const view::Compared& compared) {
                            return skill_measures(compared,
                                                  run.remark.toStdString());
                          })
                          .transform_error([&run](const view::NotCompared&) {
                            return run.remark.toStdString();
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
