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

#include "mov/core/meta.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/skill.hpp"
#include "mov/core/time.hpp"
#include "mov/core/units.hpp"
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
  const auto series_or = [&display](const ShownSeries* found, SitsOut why)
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

// ---- The runs' measures ------------------------------------------------------

std::optional<LayerId> run_of(const Measure& measure) noexcept {
  if (const auto* const model = std::get_if<ModelMeasure>(&measure)) {
    return model->layer;
  }
  if (const auto* const minus = std::get_if<ModelMinusObserved>(&measure)) {
    return minus->layer;
  }
  return std::nullopt;
}

bool is_difference(const Measure& measure) noexcept {
  const auto* const own = std::get_if<SeriesMeasure>(&measure);
  return own != nullptr ? is_difference(*own)
                        : std::holds_alternative<ModelMinusObserved>(measure);
}

std::vector<Measure> measures(std::span<const LayerId> runs) {
  std::vector<Measure> all{series_measures.begin(), series_measures.end()};
  std::ranges::for_each(runs, [&all](LayerId run) {
    all.insert(all.end(), {ModelMeasure{run}, ModelMinusObserved{run}});
  });
  return all;
}

std::optional<core::QuantityId> compared_quantity(
    const std::shared_ptr<const DisplayedSeries>& display) {
  const auto observed = member_series(SeriesMeasure::observed, display);
  if (not observed) {
    return std::nullopt;
  }
  const core::QuantityId& quantity = (*observed)->series().meta().quantity();
  if (core::is_direction(quantity)) {
    return std::nullopt;
  }
  return (*observed)->role() == SeriesRole::predicted
             ? core::QuantityId{core::Quantity::water_level}
             : quantity;
}

namespace {

/// `observed` taken from `modeled`, over all of its times.
[[nodiscard]] std::expected<std::shared_ptr<const ShownSeries>, SitsOut>
misfit_line(const ShownSeries& observed, const ShownSeries& modeled) {
  const auto out = [](const auto& why) {
    return std::unexpected{SitsOut{NotSubtracted{.why = why}}};
  };
  const core::SeriesMeta& meta = observed.series().meta();
  if (const auto can = core::comparable(meta, modeled.series().meta());
      not can) {
    return out(can.error());
  }
  // Which has a unit: else the two were refused.
  // NOLINTNEXTLINE(bugprone-unchecked-optional-access)
  const core::Unit unit = *meta.unit();
  const auto pair = core::ObsVsModel::make(
      {.observed = observed.series(), .modeled = modeled.series()}, unit);
  if (not pair) {
    return out(pair.error());
  }
  const std::span<const core::Time> times = observed.series().times();
  // Half open: the last one is in it by a millisecond.
  const auto all = times.empty()
                       ? std::nullopt
                       : std::optional{core::TimeRange::make(
                             times.front(),
                             times.back() + core::Time::duration{1})};
  if (not all or not *all) {
    return out(NoSeries{.of = NoSeries::Of::gauge});
  }
  auto line = core::misfit(*pair, **all);
  if (not line) {
    return std::visit(out, line.error());
  }
  return std::make_shared<const ShownSeries>(ShownSeries::make(
      *std::move(line), SeriesRole::model_minus_observed, 0,
      finer(observed.digits(), modeled.digits()), SeriesOrigin{},
      note_of_difference({.name = "model", .note = modeled.note()},
                         {.name = "observed", .note = observed.note()})));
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
      .minus_observed =
          observed != nullptr ? misfit_line(*observed, *modeled)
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
