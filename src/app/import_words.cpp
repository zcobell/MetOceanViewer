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

#include "mov/app/layer_words.hpp"
#include "mov/app/legacy_files.hpp"
#include "mov/app/listed.hpp"
#include "mov/app/range_field.hpp"
#include "mov/app/to_list.hpp"
#include "mov/app/to_qstring.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/series_settings.hpp"
#include "mov/core/time.hpp"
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

/// `text` as one line of at most `length` characters: a session's texts may be
/// 64 KiB long, and hold anything.
[[nodiscard]] QString one_line(const std::string& text, qsizetype length) {
  const QString line = to_qstring(text).simplified();
  if (line.size() <= length) {
    return line;
  }
  const bool splits = line[length - 2].isHighSurrogate();
  return line.first(length - (splits ? 2 : 1)) + u'…';
}
constexpr qsizetype a_name = 200;  // as the Rename dialog takes
constexpr qsizetype a_path = 1000;

[[nodiscard]] QString quoted(const std::string& text) {
  return QStringLiteral("“%1”").arg(one_line(text, a_name));
}

/// How a row of the session is called.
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

/// Whether no row has `setting` because the session's variable for it cannot be
/// read, which its warnings say once for all.
[[nodiscard]] bool lost_in_all(const FoundSession& session,
                               io::LegacySetting setting) {
  return std::ranges::contains(session.warnings,
                               io::WarningCode::skipped_variable,
                               &io::Warning::code) and
         std::ranges::all_of(session.rows, [&](const Row& row) {
           return not row or
                  std::ranges::contains(
                      row->row.unusable,
                      io::UnusableSetting{.setting = setting, .found = {}});
         });
}

void add_rows(QStringList& lines, const FoundSession& session) {
  // Loops: a row has no line, or several.
  for (const Row& row : session.rows) {
    if (not row) {
      lines << fault_line(row.error());
      continue;
    }
    for (const io::UnusableSetting& unusable : row->row.unusable) {
      const QString what = setting_name(unusable.setting);
      if (what.isEmpty() or
          (unusable.found.empty() and lost_in_all(session, unusable.setting))) {
        continue;
      }
      lines << (unusable.found.empty()
                    ? QStringLiteral("%1: its %2 can't be read.")
                          .arg(row_name(row->row.layer.name), what)
                    : QStringLiteral("%1: its %2 can't be read (%3).")
                          .arg(row_name(row->row.layer.name), what,
                               quoted(unusable.found)));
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
                               .arg(listed(parts));
}

[[nodiscard]] QString kind_name(io::FileType kind) {
  return to_qstring(view::file_kind(kind).label);
}

}  // namespace

Report report(const FoundSession& session) {
  Report out{
      .warnings = to_list(session.warnings |
                          std::views::transform([](const io::Warning& warning) {
                            return to_qstring(fetch::describe(warning));
                          })),
      .notes = {}};
  add_rows(out.warnings, session);
  if (session.rows.empty()) {
    out.warnings << QStringLiteral("The session names no files.");
  }
  if (not session.dates) {
    out.warnings
        << (session.dates.error().found.empty()
                ? QStringLiteral("The dates that it showed can't be read.")
                : QStringLiteral("The dates that it showed can't be read (%1).")
                      .arg(quoted(session.dates.error().found)));
  } else if (const auto& dates = *session.dates) {
    const core::QueryRange range = view::range_of(*dates);
    out.notes << QStringLiteral("The range is now %1, as in the session.")
                     .arg(days_text(std::get<core::Between>(range).range,
                                    QTimeZone::utc(), Years::named));
  }
  out.notes << plot_line(session.not_imported);
  out.notes.removeAll(QString{});
  return out;
}

QString layer_name(const std::string& name) { return one_line(name, a_name); }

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
      .arg(file, one_line(station_file.stored, a_path));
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
      .arg(file, listed(parts), because());
}

QString not_here(const io::LegacyPath& file) {
  const QString stored = QStringLiteral("The session has it at %1")
                             .arg(one_line(file.stored, a_path));
  const auto* const network = std::get_if<io::NetworkFile>(&file.location);
  if (network == nullptr) {
    return stored;
  }
  return QStringLiteral(
             "%1\nMetOceanViewer has not looked there: opening a file on "
             "another computer can send your login to it. Open it only if you "
             "know the computer %2.")
      .arg(stored, quoted(network->server));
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
