// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/comparison_words.hpp"

#include <QDate>
#include <QDateTime>
#include <QLocale>
#include <QString>
#include <QStringList>
#include <QTimeZone>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <expected>
#include <iterator>
#include <optional>
#include <ranges>
#include <span>
#include <utility>
#include <variant>
#include <vector>

#include "mov/app/chart_words.hpp"
#include "mov/app/displayed.hpp"
#include "mov/app/layer_words.hpp"
#include "mov/app/range_field.hpp"
#include "mov/app/to_qstring.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/filter_map.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/pair_moments.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/series_ops.hpp"
#include "mov/core/skill.hpp"
#include "mov/core/time.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/units.hpp"
#include "mov/fetch/thrown.hpp"
#include "mov/view/comparison.hpp"
#include "mov/view/series_display.hpp"
#include "mov/view/value_axis.hpp"

namespace mov::app::comparison_words {

namespace {

[[nodiscard]] QString moment(const QLocale& locale, core::Time at,
                             const Times& times) {
  return time_text(locale, at, times.zone, times.now);
}

/// "2.31 m at 08:30"; with its date where that is not `from`'s.
[[nodiscard]] QString value_at(const QLocale& locale, const QString& value,
                               core::Time at, core::Time from,
                               const Times& times) {
  const auto in_zone = [&times](core::Time t) {
    return QDateTime::fromMSecsSinceEpoch(t.time_since_epoch().count(),
                                          times.zone);
  };
  const QDateTime when = in_zone(at);
  return QStringLiteral("%1 at %2")
      .arg(value, when.date() == in_zone(from).date()
                      ? locale.toString(when, QStringLiteral("HH:mm"))
                      : moment(locale, at, times));
}

/// "a", "a and b", "a, b and c".
[[nodiscard]] QString listed(const QStringList& parts) {
  if (parts.size() < 2) {
    return parts.join(QString{});
  }
  return QStringLiteral("%1 and %2")
      .arg(parts.first(parts.size() - 1).join(QStringLiteral(", ")),
           parts.last());
}

[[nodiscard]] QString datum_name(std::optional<core::VerticalDatum> datum) {
  return datum ? to_qstring(core::to_string(*datum))
               : QStringLiteral("no datum");
}

[[nodiscard]] QString refused(core::ComparisonErrc why, const Who& who) {
  switch (why) {
    case core::ComparisonErrc::quantities_differ:
      return QStringLiteral("%1 and %2 measure different things.")
          .arg(who.run, who.gauge);
    case core::ComparisonErrc::direction:
      return QStringLiteral("Directions have no such measures.");
    case core::ComparisonErrc::observed_unit_unknown:
      return QStringLiteral("The unit of %1 is not stated.").arg(who.gauge);
    case core::ComparisonErrc::modeled_unit_unknown:
      return QStringLiteral("The unit of %1 is not stated.").arg(who.run);
    case core::ComparisonErrc::units_incompatible:
    case core::ComparisonErrc::requested_unit_incompatible:
      return QStringLiteral("The units of %1 and %2 do not convert.")
          .arg(who.run, who.gauge);
    case core::ComparisonErrc::observed_datum_unknown:
      return QStringLiteral("The datum of %1 is not stated.").arg(who.gauge);
    case core::ComparisonErrc::modeled_datum_unknown:
      return QStringLiteral("The datum of %1 is not stated.").arg(who.run);
    case core::ComparisonErrc::observed_station_zero:
      return QStringLiteral(
          "This gauge gives heights above its own zero, not above a common "
          "datum.");
    case core::ComparisonErrc::modeled_station_zero:
      return QStringLiteral(
                 "%1 has heights above its station's own zero, not above a "
                 "common datum.")
          .arg(who.run);
    case core::ComparisonErrc::datums_differ:
      return QStringLiteral("The gauge is on %1, %2 on %3.")
          .arg(datum_name(who.gauge_datum), who.run, datum_name(who.run_datum));
  }
  std::unreachable();  // the switch is total
}

[[nodiscard]] QString timing(const core::PeakDifference& peak) {
  const std::chrono::milliseconds late = peak.rounded_delay();
  if (late.count() == 0) {
    return QStringLiteral("within %1").arg(duration(peak.step));
  }
  return late.count() > 0 ? QStringLiteral("%1 late").arg(duration(late))
                          : QStringLiteral("%1 early").arg(duration(-late));
}

/// "highest at the end": the end of the time compared that the observed peak is
/// at, which is the nearer.
[[nodiscard]] QString at_edge(const core::AtEdge& edge,
                              const view::Compared& run) {
  const view::TimeSpan time = view::time_compared(run);
  const bool at_start =
      edge.observed.time - time.first < time.last - edge.observed.time;
  return QStringLiteral("%1 at the %2")
      .arg(core::peak_is_lowest(run.matched.quantity())
               ? QStringLiteral("lowest")
               : QStringLiteral("highest"),
           at_start ? QStringLiteral("start") : QStringLiteral("end"));
}

/// "not observed".
[[nodiscard]] QString withheld(const core::PeakWithheld& why,
                               const view::Compared& run) {
  return std::visit(
      core::Overloaded{
          [](const core::NotObserved&) {
            return QStringLiteral("not observed");
          },
          [&run](const core::AtEdge& edge) { return at_edge(edge, run); },
          [](const core::NotModeled&) { return QStringLiteral("not modeled"); },
          [](const core::NoPeakNearby&) {
            return QStringLiteral("no peak within %1")
                .arg(duration(core::peak_reach));
          }},
      why);
}

/// Runs whose peaks the same gap hides.
struct Hidden {
  core::Gap gap;
  std::vector<PeakOf> runs;
};

/// What withheld the runs' peaks by a gap of the gauge, by the gap, in the
/// runs' order.
[[nodiscard]] std::vector<Hidden> hidden_by_gaps(std::span<const PeakOf> runs) {
  std::vector<Hidden> hidden;
  // A loop: groups in the order of their first run, which no algorithm keeps.
  for (const PeakOf& run : runs) {
    const auto* const withheld = std::get_if<core::PeakWithheld>(&run.peak);
    const auto* const why = withheld != nullptr
                                ? std::get_if<core::NotObserved>(withheld)
                                : nullptr;
    if (why == nullptr) {
      continue;
    }
    const auto same = std::ranges::find(hidden, why->gap, &Hidden::gap);
    if (same != hidden.end()) {
      same->runs.push_back(run);
    } else {
      hidden.push_back({.gap = why->gap, .runs = {run}});
    }
  }
  return hidden;
}

class Note {
 public:
  Note(const QLocale& locale, view::LabelNotation notation, bool lowest,
       Times times)
      : locale_{locale},
        notation_{notation},
        lowest_{lowest},
        times_{std::move(times)} {}

  /// Why the gauge can have missed the peaks of the runs of `hidden`.
  [[nodiscard]] QString of_gap(const Hidden& hidden) const {
    if (hidden.gap.last_before) {
      const core::Time stop = *hidden.gap.last_before;
      return QStringLiteral("Observations stop %1, %2.")
          .arg(moment(locale_, stop, times_),
               beside(hidden.runs, stop, QStringLiteral("before"),
                      [stop](core::Time peak) { return peak > stop; }));
    }
    if (hidden.gap.first_after) {
      const core::Time start = *hidden.gap.first_after;
      return QStringLiteral("Observations begin %1, %2.")
          .arg(moment(locale_, start, times_),
               beside(hidden.runs, start, QStringLiteral("after"),
                      [start](core::Time peak) { return peak < start; }));
    }
    return QStringLiteral("Nothing was observed in this time.");
  }

  /// What else is to say of the peak of `run`; empty for nothing.
  [[nodiscard]] QString of_run(const PeakOf& run) const {
    return std::visit(
        core::Overloaded{
            [&](const core::PeakDifference& peak) {
              return peak.beyond_reach
                         ? QStringLiteral("The %1 value of %2 is %3, %4.")
                               .arg(extreme(), run.run,
                                    value(peak.beyond_reach->value, run),
                                    moment(locale_, peak.beyond_reach->time,
                                           times_))
                         : QString{};
            },
            [&](const core::PeakWithheld& why) {
              return std::visit(
                  core::Overloaded{
                      [](const core::NotObserved&) { return QString{}; },
                      [&](const core::AtEdge& edge) {
                        return QStringLiteral(
                                   "The observations are %1 at an end of the "
                                   "time compared, %2.")
                            .arg(extreme(),
                                 moment(locale_, edge.observed.time, times_));
                      },
                      [&](const core::NotModeled& gap) {
                        return QStringLiteral(
                                   "%1 has no value around the %2 "
                                   "observation, %3.")
                            .arg(run.run, extreme(),
                                 moment(locale_, gap.observed.time, times_));
                      },
                      [&](const core::NoPeakNearby& none) {
                        return QStringLiteral(
                                   "Within %1 of the %2 observation, %3, %4 "
                                   "has no peak.")
                            .arg(duration(core::peak_reach), extreme(),
                                 moment(locale_, none.observed.time, times_),
                                 run.run);
                      }},
                  why);
            }},
        run.peak);
  }

 private:
  [[nodiscard]] QString extreme() const {
    return lowest_ ? QStringLiteral("lowest") : QStringLiteral("highest");
  }
  [[nodiscard]] QString value(double value, const PeakOf& run) const {
    return chart_words::quantity(locale_, value, notation_, run.unit);
  }

  /// "before the runs' highest values: 2.31 m at 08:30 and 1.82 m at 09:00",
  /// where the peaks are `beyond` the end of the observations at `end`; else
  /// that one can have been missed.
  template <class Beyond>
  [[nodiscard]] QString beside(const std::vector<PeakOf>& runs, core::Time end,
                               const QString& side, Beyond beyond) const {
    const std::vector<QString> peaks = core::filter_map(
        runs, [&](const PeakOf& run) -> std::optional<QString> {
          const auto& why = std::get<core::NotObserved>(
              std::get<core::PeakWithheld>(run.peak));
          return why.modeled and beyond(why.modeled->time)
                     ? std::optional{value_at(locale_,
                                              value(why.modeled->value, run),
                                              why.modeled->time, end, times_)}
                     : std::nullopt;
        });
    if (peaks.empty()) {
      return QStringLiteral("so a %1 value may be missing")
          .arg(lowest_ ? QStringLiteral("lower") : QStringLiteral("higher"));
    }
    return (peaks.size() > 1 ? QStringLiteral("%1 the runs' %2 values: %3")
                             : QStringLiteral("%1 the run's %2 value: %3"))
        .arg(side, extreme(), listed(QStringList(peaks.begin(), peaks.end())));
  }

  QLocale locale_;
  view::LabelNotation notation_;
  bool lowest_;
  Times times_;
};

}  // namespace

QString signed_quantity(const QLocale& locale, double value,
                        view::LabelNotation notation, const core::Unit& unit) {
  const QString size =
      chart_words::quantity(locale, std::abs(value), notation, unit);
  const bool is_none =
      size == chart_words::quantity(locale, 0.0, notation, unit);
  const QString sign = is_none ? QString{} : locale.positiveSign();
  return value < 0.0 and not is_none ? layer_words::below_zero(size)
                                     : sign + size;
}

QString ratio(const QLocale& locale, std::optional<double> value,
              int decimals) {
  if (not value) {
    return QStringLiteral("—");
  }
  const QString size = locale.toString(std::abs(*value), 'f', decimals);
  return *value < 0.0 and size != locale.toString(0.0, 'f', decimals)
             ? layer_words::below_zero(size)
             : size;
}

QString duration(std::chrono::milliseconds time) {
  using namespace std::chrono;
  const minutes whole = std::max(minutes{1}, round<minutes>(time));
  const hours h = floor<hours>(whole);
  const minutes rest = whole - h;
  if (h == hours{0}) {
    return QStringLiteral("%1 min").arg(rest.count());
  }
  return rest == minutes{0}
             ? QStringLiteral("%1 h").arg(h.count())
             : QStringLiteral("%1 h %2 min").arg(h.count()).arg(rest.count());
}

QString days_listed(const QLocale& locale, const core::ValidRange& days) {
  const auto day = [&locale](std::chrono::sys_days on) {
    // Not from a year_month_day: QDate takes one only where the standard
    // library has all of chrono's calendar, and Apple's has not.
    return locale.toString(
        QDate{1970, 1, 1}.addDays(on.time_since_epoch().count()),
        QStringLiteral("MMM d, yyyy"));
  };
  const auto first = days.first().transform(day);
  const auto last = days.last().transform(day);
  if (first and last) {
    return QStringLiteral("%1 to %2").arg(*first, *last);
  }
  return first  ? QStringLiteral("from %1 on").arg(*first)
         : last ? QStringLiteral("until %1").arg(*last)
                : QStringLiteral("of other times");
}

QString days(const view::TimeSpan& span, const Times& times, Years years) {
  // To the last sample's day, which a range is open at.
  return core::TimeRange::make(span.first, span.last + core::Time::duration{1})
      .transform([&times, years](const core::TimeRange& range) {
        return days_text(range, times.zone, years);
      })
      .value_or(QString{});
}

QString distance(const QLocale& locale, core::Length length) {
  constexpr double kilometer = 1000.0;
  const double meters = length.as(core::LengthUnit::meter);
  return std::round(meters) < kilometer
             ? QStringLiteral("%1 m").arg(locale.toString(meters, 'f', 0))
             : QStringLiteral("%1 km").arg(
                   locale.toString(meters / kilometer, 'f', 1));
}

PeakText peak(const QLocale& locale, const view::Compared& run,
              view::LabelNotation notation) {
  return std::visit(
      core::Overloaded{[&](const core::PeakDifference& peak) {
                         return PeakText{
                             {.height = signed_quantity(locale, peak.height(),
                                                        notation, peak.unit),
                              .timing = timing(peak)}};
                       },
                       [&run](const core::PeakWithheld& why) -> PeakText {
                         return std::unexpected{withheld(why, run)};
                       }},
      run.peak);
}

QString peak_remark(const view::Compared& run) {
  return std::visit(
      core::Overloaded{
          [&run](const core::PeakDifference& peak) {
            return peak.beyond_reach
                       ? QStringLiteral(
                             "The %1 value of the run is more than %2 from "
                             "the observed peak.")
                             .arg(core::peak_is_lowest(run.matched.quantity())
                                      ? QStringLiteral("lowest")
                                      : QStringLiteral("highest"),
                                  duration(core::peak_reach))
                       : QString{};
          },
          [&run](const core::PeakWithheld& why) { return withheld(why, run); }},
      run.peak);
}

MeasureTexts measures(const QLocale& locale, const view::Compared& run,
                      view::LabelNotation notation) {
  constexpr int decimals = 2;
  const core::Skill& skill = run.skill;
  return {
      .count =
          locale.toString(static_cast<qlonglong>(run.matched.values().size())),
      .bias = signed_quantity(locale, skill.bias, notation, skill.unit),
      .rmse = chart_words::quantity(locale, skill.rmse, notation, skill.unit),
      .r_squared = ratio(locale, skill.r_squared, decimals),
      .peak = peak(locale, run, notation)};
}

QString no_measures(fetch::Thrown why) {
  switch (why) {
    case fetch::Thrown::out_of_memory:
      return QStringLiteral("There was too little memory for the numbers.");
    case fetch::Thrown::other:
      return QStringLiteral(
          "The numbers could not be worked out. That is a fault of "
          "MetOceanViewer.");
  }
  std::unreachable();  // the switch is total
}

std::optional<QString> label_of_highest(view::TileKind kind,
                                        view::SeriesRole role,
                                        const core::QuantityId& quantity) {
  const bool lowest = core::peak_is_lowest(quantity);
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

QString not_compared(const view::NotCompared& why, const Who& who,
                     const Times& times) {
  return std::visit(
      core::Overloaded{
          [&who](core::ComparisonErrc refusal) {
            return refused(refusal, who);
          },
          [&who](view::NoSeries none) {
            return none.of == view::NoSeries::Of::gauge
                       ? QStringLiteral("%1 has no observations here.")
                             .arg(who.gauge)
                       : QStringLiteral("%1 has no values here.").arg(who.run);
          },
          [&](const view::RunAtOtherTime& other) {
            return QStringLiteral("%1 covers %2.")
                .arg(who.run, days(other.covers, times, Years::named));
          },
          [&who](const core::StepTooLong& gap) {
            return QStringLiteral(
                       "%1 has no value for %2 there; %3 is the most we fill "
                       "in.")
                .arg(who.run, duration(gap.step),
                     duration(core::told_filled_step));
          },
          [](const core::TooFewTimes&) {
            return QStringLiteral("Fewer than two common times.");
          },
          [](const core::NonFiniteMoments&) {
            return QStringLiteral("The values are too large to compare.");
          }},
      why);
}

QString note(const QLocale& locale, std::span<const PeakOf> runs,
             view::LabelNotation notation, bool lowest, const Times& times) {
  const Note words{locale, notation, lowest, times};
  QStringList said;
  std::ranges::transform(
      hidden_by_gaps(runs), std::back_inserter(said),
      [&words](const Hidden& hidden) { return words.of_gap(hidden); });
  std::ranges::transform(
      runs, std::back_inserter(said),
      [&words](const PeakOf& run) { return words.of_run(run); });
  said.removeAll(QString{});
  // Runs that end together with the observations say one thing.
  said.removeDuplicates();
  return said.join(QLatin1Char(' '));
}

QString where(const QLocale& locale, std::span<const core::Length> distances,
              std::optional<core::VerticalDatum> on) {
  if (distances.empty()) {
    return {};
  }
  const QString far = distance(locale, std::ranges::max(distances));
  const bool all_as_far =
      std::ranges::all_of(distances, [&](const core::Length& length) {
        return distance(locale, length) == far;
      });
  const QString away =
      (all_as_far ? QStringLiteral("%1 away") : QStringLiteral("up to %1 away"))
          .arg(far);
  return on ? QStringLiteral("%1 · on %2")
                  .arg(away, to_qstring(core::to_string(*on)))
            : away;
}

}  // namespace mov::app::comparison_words
