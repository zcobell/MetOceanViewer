// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/layer_words.hpp"

#include <QChar>
#include <QDateTime>
#include <QLatin1Char>
#include <QLocale>
#include <QString>
#include <QStringList>
#include <QTimeZone>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <optional>
#include <ranges>
#include <span>
#include <variant>

#include "mov/app/project_layer.hpp"
#include "mov/app/to_qstring.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/hwm_stats.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/series_settings.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/time.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/core/units.hpp"
#include "mov/view/project_summary.hpp"
#include "mov/view/ring_step.hpp"
#include "mov/view/series_display.hpp"
#include "mov/view/shift_example.hpp"
#include "mov/view/station_settings.hpp"
#include "mov/view/time_amount.hpp"
#include "mov/view/time_span.hpp"

namespace mov::app::layer_words {

namespace {

[[nodiscard]] QDateTime utc(core::Time t) {
  return QDateTime::fromMSecsSinceEpoch(t.time_since_epoch().count(),
                                        QTimeZone::UTC);
}

/// "Jul 1 – Jul 3, 2015", "Dec 30, 2014 – Jan 2, 2015", "Jul 1, 2015".
[[nodiscard]] QString span_text(const QLocale& locale,
                                const view::TimeSpan& span) {
  const QDateTime first = utc(span.first);
  const QDateTime last = utc(span.last);
  const QString with_year = QStringLiteral("MMM d, yyyy");
  if (first.date() == last.date()) {
    return locale.toString(first, with_year);
  }
  const QString start = locale.toString(
      first, first.date().year() == last.date().year() ? QStringLiteral("MMM d")
                                                       : with_year);
  return QStringLiteral("%1 – %2").arg(start, locale.toString(last, with_year));
}

[[nodiscard]] QString count_of(const QLocale& locale, std::size_t n,
                               const QString& one, const QString& several) {
  return QStringLiteral("%1 %2").arg(
      locale.toString(static_cast<qulonglong>(n)), n == 1 ? one : several);
}

/// "+0.12 m": `by` in the display units.
[[nodiscard]] QString signed_height(const QLocale& locale, core::Length by,
                                    core::UnitSystem units) {
  const core::LengthUnit unit = core::units_of(units).length;
  return signed_amount(locale, by.as(unit), unit);
}

/// The shift with its sign, whatever its kind.
[[nodiscard]] QString signed_shift(const QLocale& locale,
                                   const core::SeriesMeta& meta,
                                   const core::ColumnSettings& settings,
                                   core::UnitSystem units) {
  if (not settings.shift) {
    return {};
  }
  return std::visit(
      core::Overloaded{[&](const core::Raise& raise) {
                         return signed_height(locale, raise.by, units);
                       },
                       [&](const core::Rebase& rebase) {
                         return QStringLiteral("%1, now %2")
                             .arg(signed_height(locale, rebase.by, units),
                                  to_qstring(core::to_string(rebase.onto)));
                       },
                       [&](const core::PlainOffset& offset) {
                         const core::SeriesMeta stated =
                             core::stated_meta(meta, settings.stated);
                         return signed_amount(locale, offset.by, stated.unit());
                       }},
      *settings.shift);
}

/// `settings`' factor and what `shift` says of its shift: "× 1.05, +0.12 m".
[[nodiscard]] QString with_factor(const QLocale& locale,
                                  const core::ColumnSettings& settings,
                                  const QString& shift) {
  QStringList parts{factor(locale, settings), shift};
  parts.removeAll(QString{});
  return parts.join(QStringLiteral(", "));
}

/// Each column with a factor or a shift, and what `words` says of it: a series
/// that is no height by its name, since the layer's heights are what is meant
/// without one.
template <class Words>
[[nodiscard]] QStringList shifts_of(const StationLayer& layer, Words words) {
  const std::span<const core::SeriesMeta> schema =
      layer.data()->table->schema();
  QStringList parts;
  // A loop: columns and settings side by side, some skipped.
  for (std::size_t k = 0; k < schema.size(); ++k) {
    const core::ColumnSettings& settings =
        layer.set().series.column(core::ColumnIndex{k});
    if (not settings.shift and not settings.scale) {
      continue;
    }
    const core::SeriesMeta stated =
        core::stated_meta(schema[k], settings.stated);
    const QString said = words(schema[k], settings);
    parts << (core::is_height(stated)
                  ? said
                  : QStringLiteral("%1 %2").arg(
                        to_qstring(view::quantity_title(stated)), said));
  }
  return parts;
}

/// The datum of a layer's heights.
struct HeightDatum {
  /// "NAVD88" or "datum not stated"; empty for a layer without heights.
  QString text;
  /// It has heights, and nobody said on which datum.
  bool missing;
};

/// `layer`'s, with what the user states.
[[nodiscard]] HeightDatum datum_of(const StationLayer& layer) {
  const std::span<const core::SeriesMeta> schema =
      layer.data()->table->schema();
  // A loop: the first of the columns that can have one.
  for (std::size_t k = 0; k < schema.size(); ++k) {
    const core::SeriesMeta meta = core::adjusted_meta(
        schema[k], layer.set().series.column(core::ColumnIndex{k}));
    if (core::datum_applicable(meta.quantity())) {
      return {.text = meta.datum() ? to_qstring(core::to_string(*meta.datum()))
                                   : QStringLiteral("datum not stated"),
              .missing = not meta.datum()};
    }
  }
  return {.text = {}, .missing = false};
}

/// What is wrong with a shift (core::is_of_shift). Not asked for another
/// fault; test_layer_words holds every fault against its sentence.
[[nodiscard]] QString shift_fault(core::SettingsFault fault) {
  switch (fault) {
    case core::SettingsFault::not_a_height:
      return QStringLiteral(
          "Only heights can be raised. State the unit first, under \"Units "
          "and datum\".");
    case core::SettingsFault::is_a_height:
      return QStringLiteral("This is a height: raise it instead.");
    case core::SettingsFault::no_datum_to_leave:
      return QStringLiteral(
          "State which datum the heights are on first, under \"Units and "
          "datum\".");
    case core::SettingsFault::leaves_another_datum:
      return QStringLiteral(
          "The heights were put on another datum from the one stated before. "
          "Remove that shift first, under \"Shift…\".");
    case core::SettingsFault::leaves_station_datum:
      return QStringLiteral(
          "These heights are above a station datum, which is another one at "
          "each station: one difference cannot be right for all.");
    case core::SettingsFault::same_datum:
      return QStringLiteral("The heights are on this datum already.");
    case core::SettingsFault::offset_in_another_unit:
      return QStringLiteral(
          "The shift was given in the unit stated before. Remove it first, "
          "under \"Shift…\".");
    case core::SettingsFault::not_finite:
      return QStringLiteral("This number is too large.");
    default:
      return {};
  }
}

}  // namespace

QString amount(const QLocale& locale, double value) {
  constexpr int most = 3;
  constexpr double smallest = 5e-4;
  if (value != 0.0 and std::abs(value) < smallest) {
    return locale.toString(value, 'g', 2);
  }
  // The fewest decimals that read back as the value with `most` of them.
  const QLocale plain = QLocale::c();
  const auto with = [&plain, value](int decimals) {
    return plain.toString(value, 'f', decimals).remove(QLatin1Char{','});
  };
  const double wanted = with(most).toDouble();
  const auto decimals = std::views::iota(0, most + 1);
  const auto fewest = std::ranges::find_if(
      decimals, [&](int d) { return with(d).toDouble() == wanted; });
  return locale.toString(value, 'f', fewest != decimals.end() ? *fewest : most);
}

QString below_zero(const QString& amount) { return QChar{0x2212} + amount; }

QString signed_amount(const QLocale& locale, double value,
                      const std::optional<core::Unit>& unit) {
  const QString size = amount(locale, std::abs(value));
  QString text = value < 0.0 ? below_zero(size) : locale.positiveSign() + size;
  if (unit) {
    text += QStringLiteral(" ") + to_qstring(core::symbol(*unit));
  }
  return text;
}

QString length_of_time(const QLocale& locale, std::chrono::milliseconds time) {
  const view::TimeAmount told = view::amount_of(time);
  return QStringLiteral("%1 %2").arg(amount(locale, told.count),
                                     to_qstring(view::info(told.unit).symbol));
}

QString factor(const QLocale& locale, const core::ColumnSettings& settings) {
  if (not settings.scale) {
    return {};
  }
  constexpr int digits = 6;
  const QString size = locale.toString(std::abs(*settings.scale), 'g', digits);
  return QStringLiteral("× %1").arg(*settings.scale < 0.0 ? below_zero(size)
                                                          : size);
}

QString shift(const QLocale& locale, const core::SeriesMeta& meta,
              const core::ColumnSettings& settings, core::UnitSystem units) {
  const auto* const raise =
      settings.shift ? std::get_if<core::Raise>(&*settings.shift) : nullptr;
  if (raise == nullptr) {
    return with_factor(locale, settings,
                       signed_shift(locale, meta, settings, units));
  }
  const core::LengthUnit unit = core::units_of(units).length;
  const double by = raise->by.as(unit);
  return with_factor(
      locale, settings,
      QStringLiteral("%1 %2 %3")
          .arg(by < 0.0 ? QStringLiteral("lowered") : QStringLiteral("raised"),
               amount(locale, std::abs(by)), to_qstring(core::symbol(unit))));
}

QString later(const QLocale& locale, std::chrono::milliseconds later) {
  using std::chrono::milliseconds;
  if (later == milliseconds{0}) {
    return {};
  }
  return later > milliseconds{0}
             ? QStringLiteral("%1 later").arg(length_of_time(locale, later))
             : QStringLiteral("%1 earlier").arg(length_of_time(locale, -later));
}

QString stated(const core::SeriesMeta& meta, const core::ColumnStatement& by) {
  QStringList parts;
  if (by.quantity) {
    parts << QStringLiteral("quantity %1")
                 .arg(to_qstring(
                     view::quantity_title(core::stated_meta(meta, by))));
  }
  if (by.unit) {
    parts << QStringLiteral("unit %1").arg(to_qstring(core::symbol(*by.unit)));
  }
  if (by.datum) {
    parts << QStringLiteral("datum %1")
                 .arg(to_qstring(core::to_string(*by.datum)));
  }
  return parts.isEmpty() ? QString{}
                         : QStringLiteral("%1 stated by the user")
                               .arg(parts.join(QStringLiteral(", ")));
}

view::SeriesNote series_note(const QLocale& locale,
                             const core::SeriesMeta& meta,
                             const core::SeriesSettings& settings,
                             core::ColumnIndex column, core::UnitSystem units) {
  QStringList moved{shift(locale, meta, settings.column(column), units),
                    later(locale, settings.later())};
  moved.removeAll(QString{});
  return {.moved = moved.join(QStringLiteral(", ")).toStdString(),
          .stated = stated(meta, settings.column(column).stated).toStdString()};
}

QString row_line(const QLocale& locale, const ProjectLayer& layer,
                 core::UnitSystem units) {
  const StationLayer* const stations = stations_of(layer);
  if (stations == nullptr) {
    return facts(locale, layer);
  }
  QStringList told = shifts_of(
      *stations,
      [&](const core::SeriesMeta& meta, const core::ColumnSettings& settings) {
        return shift(locale, meta, settings, units);
      });
  told << later(locale, stations->set().series.later());
  told.removeAll(QString{});
  // That the datum is missing matters more, not less, once the heights moved.
  if (const HeightDatum datum = datum_of(*stations);
      told.isEmpty() or datum.missing) {
    told << datum.text;
  }
  told.removeAll(QString{});
  QStringList parts{stations->set().role == view::LayerRole::model
                        ? QStringLiteral("Model")
                        : QStringLiteral("Observations"),
                    told.join(QStringLiteral(", "))};
  parts.removeAll(QString{});
  return parts.join(QStringLiteral(" · "));
}

QString menu_shift(const QLocale& locale, const ProjectLayer& layer,
                   core::UnitSystem units) {
  const StationLayer* const stations = stations_of(layer);
  if (stations == nullptr) {
    return {};
  }
  QStringList parts = shifts_of(
      *stations,
      [&](const core::SeriesMeta& meta, const core::ColumnSettings& settings) {
        return with_factor(locale, settings,
                           signed_shift(locale, meta, settings, units));
      });
  parts << later(locale, stations->set().series.later());
  parts.removeAll(QString{});
  return parts.join(QStringLiteral(", "));
}

QString example(const QLocale& locale, const view::ShiftExample& example,
                const core::FileStation& station, view::LayerRole role) {
  const auto told = [&](double value,
                        const std::optional<core::VerticalDatum>& datum) {
    QStringList parts{amount(locale, value)};
    if (example.unit) {
      parts << to_qstring(core::symbol(*example.unit));
    }
    if (datum) {
      parts << QStringLiteral("above") << to_qstring(core::to_string(*datum));
    }
    return parts.join(QLatin1Char{' '});
  };
  const auto& datums = example.datums;
  const auto none = std::optional<core::VerticalDatum>{};
  return QStringLiteral("At %1, the %2 highest value goes from %3 to %4.")
      .arg(to_qstring(station.name.empty() ? station.id.view()
                                           : station.name.view()),
           role == view::LayerRole::model ? QStringLiteral("run's")
                                          : QStringLiteral("layer's"),
           told(example.before, datums ? datums->before : none),
           told(example.after, datums ? datums->after : none));
}

QString fault(core::SettingsFault fault) {
  if (core::is_of_shift(fault)) {
    return shift_fault(fault);
  }
  switch (fault) {
    case core::SettingsFault::column_count:
      return QStringLiteral("These settings are of a file with other series.");
    case core::SettingsFault::quantity_known:
    case core::SettingsFault::unit_known:
    case core::SettingsFault::datum_known:
      return QStringLiteral("The file says this itself.");
    case core::SettingsFault::quantity_taken:
      return QStringLiteral(
          "Another series in this file already has this quantity.");
    case core::SettingsFault::unit_of_another_kind:
      return QStringLiteral("This quantity is not measured in this unit.");
    case core::SettingsFault::no_datum_for_quantity:
      return QStringLiteral("This quantity is not measured from a datum.");
    case core::SettingsFault::datum_of_one_station:
      return QStringLiteral(
          "A station datum is another one at each station. Choose a datum that "
          "they share.");
    case core::SettingsFault::datum_without_length:
      return QStringLiteral(
          "Only a height is above a datum, and this unit is not a length.");
    case core::SettingsFault::scale_is_zero:
      return QStringLiteral("A factor of 0 leaves nothing of the values.");
    case core::SettingsFault::scale_of_direction:
      return QStringLiteral(
          "This series is multiplied by a factor, and a direction cannot be. "
          "Remove the factor first, under \"Shift…\".");
    default:
      break;
  }
  return QStringLiteral("This is too far to move the times.");
}

QString facts(const QLocale& locale, const ProjectLayer& layer) {
  return std::visit(
      core::Overloaded{
          [&locale](const StationLayer& stations) {
            const view::ProjectSummary& summary = stations.data()->summary;
            QString count =
                count_of(locale, summary.stations, QStringLiteral("station"),
                         QStringLiteral("stations"));
            if (not summary.span) {
              return count;
            }
            // The times as they are shown, not as the file has them.
            const auto later = stations.set().series.later();
            return QStringLiteral("%1 · %2").arg(
                count, span_text(locale, {.first = summary.span->first + later,
                                          .last = summary.span->last + later}));
          },
          [&locale](const HwmLayer& marks) {
            const core::Moments& counted = marks.data()->totals.moments;
            const std::size_t dry = counted.seen() - counted.wet().n();
            const QString count =
                count_of(locale, counted.seen(), QStringLiteral("mark"),
                         QStringLiteral("marks"));
            return dry == 0
                       ? count
                       : QStringLiteral("%1 · %2 dry")
                             .arg(count, locale.toString(
                                             static_cast<qulonglong>(dry)));
          }},
      layer.content);
}

QString covered(const QLocale& locale, std::span<const view::RingPlace> rings) {
  const auto under = std::ranges::count_if(
      rings, [](const view::RingPlace& ring) { return not ring.step; });
  if (under == 0) {
    return {};
  }
  return QStringLiteral("%1 of %2 lie under later layers")
      .arg(locale.toString(static_cast<qulonglong>(under)),
           count_of(locale, rings.size(), QStringLiteral("station"),
                    QStringLiteral("stations")));
}

QString spoken(const QLocale& locale, const ProjectLayer& layer,
               core::UnitSystem units, std::span<const view::RingPlace> rings) {
  QStringList parts{row_line(locale, layer, units), facts(locale, layer),
                    covered(locale, rings)};
  parts.removeAll(QString{});
  // Of a layer of marks the first two are the same.
  parts.removeDuplicates();
  return parts.join(QStringLiteral(", "));
}

}  // namespace mov::app::layer_words
