// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/import_words.hpp"

#include <QChar>
#include <QLatin1Char>
#include <QLocale>
#include <QString>
#include <QStringList>
#include <QTimeZone>
#include <algorithm>
#include <chrono>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <variant>
#include <vector>

#include "mov/app/import_report.hpp"
#include "mov/app/joined_words.hpp"
#include "mov/app/layer_words.hpp"
#include "mov/app/legacy_files.hpp"
#include "mov/app/range_field.hpp"
#include "mov/app/to_list.hpp"
#include "mov/app/to_qstring.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/series_settings.hpp"
#include "mov/core/time.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/units.hpp"
#include "mov/core/vector_columns.hpp"
#include "mov/fetch/describe.hpp"
#include "mov/io/file_type.hpp"
#include "mov/io/legacy_path.hpp"
#include "mov/io/legacy_session.hpp"
#include "mov/io/warning.hpp"
#include "mov/view/add_data.hpp"
#include "mov/view/legacy_import.hpp"
#include "mov/view/run_answers.hpp"

namespace mov::app::import_words {

namespace {

/// `text` as one line that has nothing in it which cannot be seen: a session's
/// texts can hold anything. A `\\` stays one, for v4's paths are full of them.
[[nodiscard]] QString one_line(const std::string& text) {
  const QStringList parts = to_qstring(text).simplified().split(u'\\');
  return to_list(parts | std::views::transform([](const QString& part) {
                   return to_qstring(fetch::printable(part.toStdString()));
                 }))
      .join(u'\\');
}

/// The first `length` characters of `line`, or fewer: not half of one that
/// UTF-16 has in two.
[[nodiscard]] QString start_of(const QString& line, qsizetype length) {
  return line.first(
      length > 0 and line[length - 1].isHighSurrogate() ? length - 1 : length);
}
[[nodiscard]] QString end_of(const QString& line, qsizetype length) {
  return line.last(length > 0 and line[line.size() - length].isLowSurrogate()
                       ? length - 1
                       : length);
}
/// `line` in at most `length` characters: without its end, or its middle.
[[nodiscard]] QString cut(const QString& line, qsizetype length) {
  return line.size() <= length ? line : start_of(line, length - 1) + u'…';
}
[[nodiscard]] QString cut_inside(const QString& line, qsizetype length) {
  return line.size() <= length ? line
                               : start_of(line, length / 2) + u'…' +
                                     end_of(line, (length - 1) / 2);
}
constexpr qsizetype a_name = 200;  // as the Rename dialog takes
/// It ends in the file's name. That of a server ends in whose it is, and the
/// longest that can be asked for has 253.
constexpr qsizetype a_path = 300;

[[nodiscard]] QString path_text(const io::LegacyPath& file) {
  return cut_inside(one_line(file.stored), a_path);
}

[[nodiscard]] QString quoted(const std::string& text) {
  return QStringLiteral("“%1”").arg(cut(one_line(text), a_name));
}

/// How a row without a file is called.
[[nodiscard]] QString row_name(const std::string& name) {
  return name.empty() ? QStringLiteral("A series without a name")
                      : quoted(name);
}

[[nodiscard]] QString fault_line(const io::RowFault& fault) {
  const QString name = row_name(fault.name);
  switch (fault.why) {
    case io::LegacyPathFault::empty:
      return QStringLiteral("%1: the session names no file for it.").arg(name);
    case io::LegacyPathFault::too_long:
      return QStringLiteral("%1: the name of its file is too long.").arg(name);
    case io::LegacyPathFault::invalid_utf8:
      return QStringLiteral("%1: the name of its file can't be read.")
          .arg(name);
    case io::LegacyPathFault::no_file_name:
      break;
  }
  return QStringLiteral("%1: the session names no file, but %2.")
      .arg(name, quoted(fault.found));
}

/// Empty for what is of D-Flow FM alone, which has its own line.
[[nodiscard]] QString setting_name(io::LegacySetting setting) {
  switch (setting) {
    case io::LegacySetting::name:
      return QStringLiteral("name");
    case io::LegacySetting::color:
      return QStringLiteral("color");
    case io::LegacySetting::kind:
      return QStringLiteral("kind of file");
    case io::LegacySetting::cold_start:
      return QStringLiteral("cold start");
    case io::LegacySetting::station_file:
      return QStringLiteral("station file");
    case io::LegacySetting::crs:
      return QStringLiteral("coordinate system");
    case io::LegacySetting::multiplier:
      return QStringLiteral("factor");
    case io::LegacySetting::y_shift:
      return QStringLiteral("shift of the values");
    case io::LegacySetting::time_shift:
      return QStringLiteral("shift in time");
    case io::LegacySetting::shown:
      return QStringLiteral("check mark");
    case io::LegacySetting::line_style:
      return QStringLiteral("line style");
    case io::LegacySetting::dflow_layer:
    case io::LegacySetting::dflow_variable:
      break;
  }
  return {};
}

using Row = std::expected<FoundRow, io::RowFault>;

/// The settings that no row has because the session's variables for them cannot
/// be read, which its warnings say once for all.
[[nodiscard]] std::vector<io::LegacySetting> lost_in_all(
    const FoundLegacySession& session) {
  const auto first = std::ranges::find_if(session.rows, &Row::has_value);
  if (first == session.rows.end() or
      not std::ranges::contains(session.warnings,
                                io::WarningCode::skipped_variable,
                                &io::Warning::code)) {
    return {};
  }
  return core::to_vector(
      (*first)->row.unusable |
      std::views::filter([&](const io::UnusableSetting& unusable) {
        return unusable.found.empty() and
               std::ranges::all_of(session.rows, [&](const Row& row) {
                 return not row or
                        std::ranges::contains(row->row.unusable, unusable);
               });
      }) |
      std::views::transform(&io::UnusableSetting::setting));
}

void warn_of_rows(ImportReport& report, const FoundLegacySession& session) {
  const std::vector<io::LegacySetting> in_all = lost_in_all(session);
  // Loops: a row has no line, or several.
  for (const Row& row : session.rows) {
    if (not row) {
      report.warn(fault_line(row.error()));
      continue;
    }
    for (const io::UnusableSetting& unusable : row->row.unusable) {
      const QString what = setting_name(unusable.setting);
      if (what.isEmpty() or (unusable.found.empty() and
                             std::ranges::contains(in_all, unusable.setting))) {
        continue;
      }
      const QString name = file_name(row->row.looks.name, row->row.file);
      report.warn(
          unusable.found.empty()
              ? QStringLiteral("%1: its %2 can't be read.").arg(name, what)
              : QStringLiteral("%1: its %2 can't be read (%3).")
                    .arg(name, what, quoted(unusable.found)));
    }
  }
}

[[nodiscard]] QString time_text(core::Time time) {
  const view::StartEntry entry = view::start_entry(time);
  return QStringLiteral("%1 %2 UTC")
      .arg(to_qstring(entry.date), to_qstring(entry.time));
}

[[nodiscard]] QString plot_line(const io::LegacyNotImported& plot) {
  QStringList parts;
  if (plot.title) {
    parts << QStringLiteral("title");
  }
  if (plot.axis_labels) {
    parts << QStringLiteral("axis labels");
  }
  if (plot.y_range) {
    parts << QStringLiteral("y range");
  }
  return parts.isEmpty() ? QString{}
                         : QStringLiteral("Not taken over: the plot's %1.")
                               .arg(joined_words(parts));
}

[[nodiscard]] QString kind_name(io::FileType kind) {
  return to_qstring(view::file_kind(kind).label);
}

}  // namespace

ImportReport report(const FoundLegacySession& session) {
  ImportReport out;
  std::ranges::for_each(session.warnings, [&out](const io::Warning& warning) {
    out.warn(to_qstring(fetch::describe(warning)));
  });
  warn_of_rows(out, session);
  if (session.rows.empty()) {
    out.warn(QStringLiteral("The session names no files."));
  }
  if (not session.dates) {
    const std::string& found = session.dates.error().found;
    out.warn(
        found.empty()
            ? QStringLiteral("The dates that it showed can't be read.")
            : QStringLiteral("The dates that it showed can't be read (%1).")
                  .arg(quoted(found)));
  }
  if (const QString plot = plot_line(session.not_imported);
      not plot.isEmpty()) {
    out.note(plot);
  }
  return out;
}

QString layer_name(const std::string& name) {
  return cut(one_line(name), a_name);
}

QString own_name(const io::LegacyPath& file) {
  const std::u8string name = file.file_name.u8string();
  return cut_inside(one_line({name.begin(), name.end()}), a_name);
}

QString file_name(const std::string& name, const io::LegacyPath& file) {
  const QString own = own_name(file);
  const QString given = layer_name(name);
  return given.isEmpty() or given == own
             ? own
             : QStringLiteral("%1 (%2)").arg(given, own);
}

QString range_is(core::TimeRange days) {
  return QStringLiteral("The range is now %1, as in the session.")
      .arg(days_text(days, QTimeZone::utc(), Years::named));
}

QString range_stays(core::TimeRange days, const QString& why) {
  return QStringLiteral("The range is not changed. The session showed %1. %2.")
      .arg(days_text(days, QTimeZone::utc(), Years::named), why);
}

QString runs_moved() {
  return QStringLiteral(
      "MetOceanViewer 4 drew ADCIRC runs in your computer's time zone. Here "
      "they are in UTC, so they can be some hours from where they were.");
}

QString other_kind(const QString& file, const io::LegacyKindHint& said,
                   io::FileType found) {
  const QStringList kinds = to_list(
      said.candidates() | std::views::transform([](io::LegacyFileKind kind) {
        return kind_name(io::file_type_of(kind));
      }));
  return QStringLiteral("%1: the session took it for %2. It is %3.")
      .arg(file, kinds.join(QStringLiteral(" or ")), kind_name(found));
}

QString other_start(const QString& file, core::Time said, core::Time found) {
  return QStringLiteral(
             "%1: the run started on %2, as the file says. The session had %3.")
      .arg(file, time_text(found), time_text(said));
}

QString no_station_file(const QString& file,
                        const io::LegacyPath& station_file) {
  return (std::holds_alternative<io::NetworkFile>(station_file.location)
              ? QStringLiteral("%1: its station file is on another computer. "
                               "MetOceanViewer has not looked there: %2")
              : QStringLiteral("%1: its station file was not found: %2"))
      .arg(file, path_text(station_file));
}

QString lost(const QLocale& locale, const QString& file,
             std::span<const core::SeriesMeta> schema,
             const view::LostCalibration& calibration) {
  QStringList parts;
  if (calibration.left.scale() != 1.0) {
    parts << QStringLiteral("the factor %1")
                 .arg(layer_words::factor(locale,
                                          {.scale = calibration.left.scale()}));
  }
  if (calibration.left.offset() != 0.0) {
    parts << QStringLiteral("the shift by %1")
                 .arg(layer_words::signed_amount(
                     locale, calibration.left.offset(), schema.front().unit()));
  }
  const auto because = [&] {
    if (calibration.fault == core::SettingsFault::scale_is_zero) {
      return QStringLiteral("It leaves nothing of the values.");
    }
    if (calibration.fault) {
      return QStringLiteral("It does not go with this series.");
    }
    return core::derived_columns(schema).empty()
               ? QStringLiteral("The file has several series.")
               : QStringLiteral(
                     "Here the speed is computed from its two components.");
  };
  return QStringLiteral("%1: not taken over: %2. %3")
      .arg(file, joined_words(parts), because());
}

QString near_factor(const QLocale& locale, const QString& file,
                    const view::NearMenuFactor& factor) {
  return QStringLiteral(
             "%1: the factor %2 is kept. It is nearly the one from %3 to %4. "
             "If "
             "it was there to change the unit, remove it under Shift: the "
             "display units do that here.")
      .arg(file, layer_words::factor(locale, {.scale = factor.kept}),
           to_qstring(core::symbol(factor.from)),
           to_qstring(core::symbol(factor.to)));
}

QString not_here(const io::LegacyPath& file) {
  QString stored =
      QStringLiteral("The session has it at %1").arg(path_text(file));
  const auto* const network = std::get_if<io::NetworkFile>(&file.location);
  if (network == nullptr) {
    return stored;
  }
  return QStringLiteral(
             "%1\nOpening a file on another computer can send your login to "
             "it, so MetOceanViewer asks first. Open it only if you know the "
             "computer “%2”.")
      .arg(stored, cut_inside(one_line(network->server), a_path));
}

QString not_there(const io::LegacyPath& file, const QString& folder) {
  return QStringLiteral("%1\nIt is not in “%2” either.")
      .arg(not_here(file), folder);
}

QString not_opened(const io::LegacyPath& file, const QString& why) {
  return why.isEmpty() ? not_here(file)
                       : QStringLiteral("%1\n%2").arg(why, not_here(file));
}

QString shift_question(const QLocale& locale, std::chrono::milliseconds by) {
  const QString size =
      layer_words::length_of_time(locale, std::chrono::abs(by));
  return QStringLiteral(
             "This run is shifted by %1. MetOceanViewer 4 drew ADCIRC runs in "
             "your computer's time zone. Was the shift there to correct that?")
      .arg(by < std::chrono::milliseconds{0} ? layer_words::below_zero(size)
                                             : locale.positiveSign() + size);
}

}  // namespace mov::app::import_words
