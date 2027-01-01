// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/compare.hpp"

#include <algorithm>
#include <expected>
#include <initializer_list>
#include <memory>
#include <optional>
#include <ranges>
#include <span>
#include <variant>
#include <vector>

#include "mov/core/overloaded.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/skill.hpp"
#include "mov/core/time.hpp"
#include "mov/view/comparison.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/observed_choice.hpp"
#include "mov/view/pairing.hpp"
#include "mov/view/series_display.hpp"
#include "mov/view/series_origin.hpp"
#include "mov/view/value_digits.hpp"

namespace mov::view {

namespace {

/// The first series of `role`; nullptr without one.
const ShownSeries* first_of(SeriesRole role, const DisplayedSeries& display) {
  const auto found =
      std::ranges::find(display.series, role, &ShownSeries::role);
  return found == display.series.end() ? nullptr : &*found;
}

/// The first series of the first of `roles` that has one.
const ShownSeries* first_of(std::initializer_list<SeriesRole> roles,
                            const DisplayedSeries& display) {
  for (const SeriesRole role : roles) {
    if (const ShownSeries* found = first_of(role, display)) {
      return found;
    }
  }
  return nullptr;
}

/// The series that a run's station is compared by: its water level, else its
/// first; nullptr without a run's series.
const ShownSeries* of_run(const DisplayedSeries& display) {
  const auto level =
      std::ranges::find_if(display.series, [](const ShownSeries& s) {
        return s.role() == SeriesRole::model and
               s.series().meta().quantity() ==
                   core::QuantityId{core::Quantity::water_level};
      });
  return level != display.series.end() ? &*level
                                       : first_of(SeriesRole::model, display);
}

/// Why `display`, which has no residual, has none. With a prediction it is
/// the observed half that is missing; without one it is the prediction (a wave
/// height, a gauge without tides).
SitsOut no_residual(const DisplayedSeries& display) {
  if (display.residual_error) {
    return ResidualUndefined{.why = *display.residual_error};
  }
  if (display.series.empty() or
      first_of(SeriesRole::predicted, display) != nullptr) {
    return NoObservations{};
  }
  return NoPredictions{};
}

}  // namespace

std::expected<std::shared_ptr<const ShownSeries>, SitsOut> member_series(
    SeriesMeasure measure,
    const std::shared_ptr<const DisplayedSeries>& display) {
  const auto series_or = [&display](const ShownSeries* found,
                                    const SitsOut& why)
      -> std::expected<std::shared_ptr<const ShownSeries>, SitsOut> {
    if (found == nullptr) {
      return std::unexpected{why};
    }
    return std::shared_ptr<const ShownSeries>{display, found};
  };
  switch (measure) {
    case SeriesMeasure::observed: {
      const ShownSeries* const run = of_run(*display);
      return series_or(run != nullptr
                           ? run
                           : first_of({SeriesRole::observed, SeriesRole::other,
                                       SeriesRole::predicted},
                                      *display),
                       NoObservations{});
    }
    case SeriesMeasure::predicted:
      return series_or(first_of(SeriesRole::predicted, *display),
                       NoPredictions{});
    case SeriesMeasure::residual:
      break;
  }
  return series_or(first_of(SeriesRole::residual, *display),
                   no_residual(*display));
}

bool is_stand_in(const Measure& measure, const ShownSeries& series) {
  return measure == Measure{SeriesMeasure::observed} and
         series.role() == SeriesRole::predicted;
}

// ---- The runs' measures ----

std::optional<LayerId> run_of(const Measure& measure) {
  return std::visit(
      core::Overloaded{
          [](SeriesMeasure) { return std::optional<LayerId>{}; },
          [](ModelMeasure of) { return std::optional{of.layer}; },
          [](ModelMinusObserved of) { return std::optional{of.layer}; }},
      measure);
}

bool is_difference(const Measure& measure) {
  return std::visit(
      core::Overloaded{[](SeriesMeasure own) { return is_difference(own); },
                       [](ModelMeasure) { return false; },
                       [](ModelMinusObserved) { return true; }},
      measure);
}

std::vector<Measure> measures(std::span<const LayerId> runs) {
  std::vector<Measure> all{series_measures.begin(), series_measures.end()};
  std::ranges::for_each(runs, [&all](LayerId run) {
    all.insert(all.end(), {ModelMeasure{run}, ModelMinusObserved{run}});
  });
  return all;
}

std::expected<core::QuantityId, SitsOut> compared_quantity(
    const std::shared_ptr<const DisplayedSeries>& display) {
  using Out = std::expected<core::QuantityId, SitsOut>;
  return member_series(SeriesMeasure::observed, display)
      .and_then([](const std::shared_ptr<const ShownSeries>& observed) -> Out {
        const core::QuantityId& quantity = observed->series().meta().quantity();
        if (core::is_direction(quantity)) {
          return std::unexpected{SitsOut{OnlyDirection{}}};
        }
        return observed->role() == SeriesRole::predicted
                   ? core::QuantityId{core::Quantity::water_level}
                   : quantity;
      });
}

namespace {

/// `gauge`, which is what of the member `against` is, taken from `modeled`,
/// over all of its times.
[[nodiscard]] std::expected<std::shared_ptr<const ShownSeries>, SitsOut>
misfit_line(const ShownSeries& gauge, const ShownSeries& modeled,
            const ComparedWith& against) {
  const auto out = [&](const auto& why) {
    return std::unexpected{
        SitsOut{NotSubtracted{.why = why,
                              .against = against,
                              .gauge_datum = gauge.series().meta().datum(),
                              .run_datum = modeled.series().meta().datum()}}};
  };
  const auto pair = paired(gauge.series(), modeled.series());
  if (not pair) {
    return out(pair.error());
  }
  const std::span<const core::Time> times = gauge.series().times();
  // Half open: the last one is in it by a millisecond.
  const auto all =
      times.empty()
          ? std::nullopt
          : std::optional{core::TimeRange::make(
                times.front(), times.back() + core::Time::duration{1})};
  if (not all or not *all) {
    return out(NoSeries{.of = NoSeries::Of::gauge});
  }
  auto line = core::misfit(*pair, **all);
  if (not line) {
    return std::visit(out, line.error());
  }
  const bool of_tide = std::holds_alternative<PredictedTide>(against);
  return std::make_shared<const ShownSeries>(ShownSeries::make(
      *std::move(line), SeriesRole::model_minus_observed, 0,
      finer(gauge.digits(), modeled.digits()), SeriesOrigin{},
      note_of_difference(
          {.name = "model", .note = modeled.note()},
          {.name = of_tide ? "predicted" : "observed", .note = gauge.note()})));
}

}  // namespace

RunAnswer run_lines(const std::shared_ptr<const DisplayedSeries>& member,
                    const std::shared_ptr<const DisplayedSeries>& run,
                    const ComparedWith& against,
                    const core::QuantityId& quantity) {
  const ShownSeries* const modeled = modeled_series(*run, quantity);
  if (modeled == nullptr) {
    return std::unexpected{SitsOut{NoStationOfRun{}}};
  }
  const ShownSeries* const observed = observed_series(*member, against);
  return RunLines{
      .run = run,
      .model = std::shared_ptr<const ShownSeries>{run, modeled},
      .minus_observed = observed != nullptr
                            ? misfit_line(*observed, *modeled, against)
                        : std::holds_alternative<PredictedTide>(against)
                            ? std::unexpected{SitsOut{NoPredictions{}}}
                            : std::unexpected{SitsOut{NoObservations{}}}};
}

RunAnswer own_run_lines(const std::shared_ptr<const DisplayedSeries>& member) {
  return member_series(SeriesMeasure::observed, member)
      .transform([&member](std::shared_ptr<const ShownSeries> own) {
        return RunLines{
            .run = member,
            .model = std::move(own),
            .minus_observed = std::unexpected{SitsOut{NoObservations{}}}};
      });
}

std::expected<std::shared_ptr<const ShownSeries>, SitsOut> run_series(
    const Measure& measure, const RunLines& lines) {
  if (std::holds_alternative<ModelMinusObserved>(measure)) {
    return lines.minus_observed;
  }
  return lines.model;
}

}  // namespace mov::view
