// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/export_words.hpp"

#include <QString>
#include <QStringList>
#include <QtCore/QtTypes>
#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "mov/app/export_source.hpp"
#include "mov/app/message.hpp"
#include "mov/app/to_list.hpp"
#include "mov/app/to_message.hpp"
#include "mov/app/toast.hpp"
#include "mov/app/write_error.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/station.hpp"
#include "mov/core/units.hpp"
#include "mov/fetch/describe.hpp"
#include "mov/io/error.hpp"
#include "mov/io/file_written.hpp"
#include "mov/io/series_table.hpp"
#include "mov/io/warning.hpp"
#include "mov/view/compare.hpp"
#include "mov/view/compare_slot.hpp"
#include "mov/view/export.hpp"

namespace mov::app {

namespace {

/// Text from outside.
[[nodiscard]] QString shown(std::string_view text) {
  return QString::fromStdString(fetch::printable(text));
}

[[nodiscard]] QString id_of(const core::StationKey& station) {
  return shown(station.view());
}

[[nodiscard]] QString letter(view::CompareSlot slot) {
  return QString{QLatin1Char{slot.letter()}};
}

/// Within a sentence: "water level", or a generic quantity's token.
[[nodiscard]] QString quantity_name(const core::QuantityId& quantity) {
  const auto* registry = std::get_if<core::Quantity>(&quantity);
  if (registry == nullptr) {
    return shown(core::token(quantity));
  }
  QString name = shown(core::info(*registry).long_name);
  name[0] = name[0].toLower();
  return name;
}

[[nodiscard]] QString datum_name(
    const std::optional<core::VerticalDatum>& datum) {
  return datum ? shown(core::to_string(*datum)) : QStringLiteral("no datum");
}

/// "in m".
[[nodiscard]] QString in_unit(const std::optional<core::Unit>& unit) {
  return unit ? QStringLiteral("in %1").arg(shown(core::symbol(*unit)))
              : QStringLiteral("without a unit");
}

// ---- Why there is no plan ----

[[nodiscard]] QString format_name(view::DataFormat format) {
  switch (format) {
    case view::DataFormat::csv:
      return QStringLiteral("CSV");
    case view::DataFormat::imeds:
      return QStringLiteral("IMEDS");
    case view::DataFormat::station_netcdf:
      break;
  }
  return QStringLiteral("station netCDF");
}

[[nodiscard]] QString format_name(view::ImageFormat format) {
  switch (format) {
    case view::ImageFormat::png:
      return QStringLiteral("PNG");
    case view::ImageFormat::pdf:
      break;
  }
  return QStringLiteral("PDF");
}

[[nodiscard]] QString format_name(const view::ExportRequest& request) {
  return std::visit([](const auto& r) { return format_name(r.format); },
                    request);
}

[[nodiscard]] bool is_imeds(const view::ExportRequest& request) {
  const auto* data = std::get_if<view::DataExport>(&request);
  return data != nullptr and data->format == view::DataFormat::imeds;
}

[[nodiscard]] QString nothing_words(view::NothingReason why,
                                    const view::ExportRequest& request) {
  using enum view::NothingReason;
  switch (why) {
    case nothing_there:
      return QStringLiteral("The chart has no data.");
    case all_hidden:
      return std::holds_alternative<view::ImageExport>(request)
                 ? QStringLiteral("Every series is hidden. Show one first.")
                 : QStringLiteral(
                       "Every series is hidden. Show one, or export all "
                       "series.");
    case members_hidden:
      return std::holds_alternative<view::ImageExport>(request)
                 ? QStringLiteral("Every station is hidden. Show one first.")
                 : QStringLiteral(
                       "Every station is hidden. Show one, or export "
                       "everything fetched.");
    case only_computed:
      return QStringLiteral(
          "What is shown is computed from two series, and an IMEDS file holds "
          "one of each station. Export CSV.");
    case members_left_out:
      return QStringLiteral("None of the stations has data ready to export.");
    case only_predictions:
      return QStringLiteral(
          "The stations have only predictions, and an IMEDS file could not say "
          "so. Compare Predicted, or export CSV.");
    case no_window:
      return QStringLiteral("The chart has no data, and so no time range.");
    case no_samples:
      break;
  }
  return QStringLiteral("The chart has no data in this range.");
}

/// The body of a problem of `request`: what is in the way, then what to do.
class ProblemWords {
 public:
  ProblemWords(const view::ExportRequest& request,
               std::span<const view::NamedStation> stations)
      : request_{&request},
        stations_{stations},
        format_{format_name(request)} {}

  QString operator()(const view::NothingToExport& e) const {
    const bool some_load = std::ranges::contains(
        e.skipped, view::SkipReason{view::NotReady::loading},
        &view::SkippedMember::why);
    return e.why == view::NothingReason::members_left_out and some_load
               ? QStringLiteral("The stations' data are still loading.")
               : nothing_words(e.why, *request_);
  }
  QString operator()(const view::DuplicateStation& e) const {
    return QStringLiteral(
               "Stations %1 and %2 have one id, %3, and the file could not "
               "tell them apart. Remove one of them.")
        .arg(letter(e.first), letter(e.second), id_of(e.station));
  }
  QString operator()(const view::NoPosition& e) const {
    return QStringLiteral(
               "The position of station %1 is not known, and %2 needs it. "
               "Export CSV instead.")
        .arg(name_of(e.station), format_);
  }
  QString operator()(const io::DuplicateQuantity& e) const {
    return QStringLiteral(
               "Station %1 has two series of %2, and a file holds one. Hide "
               "one of them and export the shown series.")
        .arg(name_of(e.station), quantity_name(e.quantity));
  }
  QString operator()(const view::ImedsOneSeriesPerStation& e) const {
    return QStringLiteral(
               "IMEDS holds one series per station, and station %1 has more. "
               "Hide the others and export the shown series, or export CSV.")
        .arg(name_of(e.station));
  }
  QString operator()(const view::ImedsOneQuantity& e) const {
    return QStringLiteral(
               "IMEDS holds one quantity: station %1 has %2, and station %3 "
               "has %4. Export CSV instead.")
        .arg(name_of(e.first_station), quantity_name(e.expected),
             name_of(e.station), quantity_name(e.found));
  }
  QString operator()(const io::QuantityConflict& e) const {
    return QStringLiteral(
               "The %1 of station %2 is not the same quantity as that of "
               "station %3, and %4 holds one quantity of each name. Export "
               "CSV instead.")
        .arg(shown(e.token), name_of(e.station), name_of(e.first_station),
             format_);
  }
  QString operator()(const io::DatumConflict& e) const {
    // One datum for all of an IMEDS file (Q29), for each variable of a station
    // netCDF file (Q23). A CSV names each row's.
    const QString rule =
        is_imeds(*request_)
            ? QStringLiteral("An IMEDS file holds one datum")
            : QStringLiteral(
                  "A station netCDF file holds one datum per quantity");
    return QStringLiteral(
               "%1; export CSV, or compare stations on one datum. The %2 is "
               "on %3 at station %4 and on %5 at station %6.")
        .arg(rule, quantity_name(e.quantity), datum_name(e.expected),
             name_of(e.first_station), datum_name(e.found), name_of(e.station));
  }
  QString operator()(const io::UnitConflict& e) const {
    return QStringLiteral(
               "The %1 is %2 at station %3 and %4 at station %5, which do not "
               "convert to each other. Export CSV instead.")
        .arg(quantity_name(e.quantity), in_unit(e.expected),
             name_of(e.first_station), in_unit(e.found), name_of(e.station));
  }
  QString operator()(const view::ImedsOneName& e) const {
    return QStringLiteral(
               "IMEDS names its stations without their ids, and stations %1 "
               "and %2 would both be %3. Export CSV instead.")
        .arg(id_of(e.first), id_of(e.second), shown(e.name));
  }
  QString operator()(const io::FormatError& e) const {
    return to_message(io::Error{e}).body;
  }

 private:
  [[nodiscard]] QString name_of(const core::StationKey& id) const {
    const auto named =
        std::ranges::find(stations_, id, &view::NamedStation::id);
    if (named == stations_.end() or named->name.empty() or
        std::ranges::count(stations_, named->name, &view::NamedStation::name) >
            1) {
      return id_of(id);
    }
    return shown(named->name.view());
  }

  const view::ExportRequest* request_;
  std::span<const view::NamedStation> stations_;
  QString format_;
};

/// `line` of each of `members`.
template <class Member, class Line>
[[nodiscard]] QStringList lines_of(const std::vector<Member>& members,
                                   Line line) {
  return to_list(members | std::views::transform(line));
}

[[nodiscard]] QString name_of(const view::NamedStation& station) {
  return station.name.empty() ? id_of(station.id) : shown(station.name.view());
}

/// "D Shell Beach".
[[nodiscard]] QString called(view::CompareSlot slot,
                             const view::NamedStation& station) {
  return QStringLiteral("%1 %2").arg(letter(slot), name_of(station));
}

[[nodiscard]] QString out_of_view_line(const view::NamedMember& member) {
  return QStringLiteral("%1: no data in the visible window")
      .arg(called(member.slot, member.station));
}

[[nodiscard]] QString computed_line(std::string_view name) {
  return QStringLiteral("%1: computed from its components").arg(shown(name));
}

[[nodiscard]] QString altered_line(const view::AlteredSeries& altered) {
  QStringList done{shown(altered.note.moved), shown(altered.note.stated)};
  done.removeAll(QString{});
  const QString line = QStringLiteral("%1: %2").arg(
      shown(altered.series), done.join(QStringLiteral("; ")));
  const auto of_station = [&line](const QString& station) {
    return QStringLiteral("%1, %2").arg(station, line);
  };
  return std::visit(
      core::Overloaded{[&](view::OnlyStation) { return QString{line}; },
                       [&](view::OneOfSeveral) {
                         return of_station(name_of(altered.station));
                       },
                       [&](view::CompareSlot slot) {
                         return of_station(called(slot, altered.station));
                       }},
      altered.of);
}

/// " 1 station was left out.", or `several` with their number in it; "" for
/// none.
[[nodiscard]] QString counted(std::size_t count, const QString& one,
                              const QString& several) {
  if (count == 0) {
    return {};
  }
  return count == 1 ? one : several.arg(static_cast<qulonglong>(count));
}

// ---- Why a member is left out ----

[[nodiscard]] QString not_ready_words(view::NotReady why) {
  using enum view::NotReady;
  switch (why) {
    case loading:
      return QStringLiteral("still loading");
    case failed:
      return QStringLiteral("its download failed");
    case stalled:
      return QStringLiteral("its download stopped responding");
    case cancelled:
      return QStringLiteral("its download was cancelled");
    case not_offered:
      return QStringLiteral("it does not offer this data");
    case held_back:
      return QStringLiteral("its data are not loaded yet");
    case unlisted:
      break;
  }
  return QStringLiteral("its network's station list is not loaded");
}

[[nodiscard]] QString sits_out_words(const view::SitsOut& why) {
  return std::visit(
      core::Overloaded{
          [](view::NoObservations) {
            return QStringLiteral("no observations");
          },
          [](view::NoPredictions) { return QStringLiteral("no predictions"); },
          [](view::ResidualUndefined) { return QStringLiteral("no residual"); },
          [](view::NoStationOfRun) {
            return QStringLiteral("no station of the run there");
          },
          [](const view::NotSubtracted&) {
            return QStringLiteral(
                "its observations can't be "
                "subtracted from the run");
          }},
      why);
}

[[nodiscard]] QString skip_words(const view::SkipReason& why) {
  return std::visit(
      core::Overloaded{[](view::NotReady w) { return not_ready_words(w); },
                       [](const view::SitsOut& w) { return sits_out_words(w); },
                       [](view::NoSamples) {
                         return QStringLiteral("no data in the range");
                       },
                       [](view::OnlyPredictions) {
                         return QStringLiteral("only predictions");
                       },
                       [](view::OnlyComputed) {
                         return QStringLiteral("only a computed series");
                       }},
      why);
}

// ---- The toasts ----

/// The file's name and its folder, as the user knows them.
[[nodiscard]] QString name_of(const std::filesystem::path& file) {
  return QString::fromStdString(fetch::printable_path(file.filename()));
}
[[nodiscard]] QString folder_of(const std::filesystem::path& file) {
  return QString::fromStdString(fetch::printable_path(file.parent_path()));
}

[[nodiscard]] Toast toast(Toast::Kind kind, Message message) {
  return Toast{
      .kind = kind, .message = std::move(message), .origin = std::nullopt};
}

/// Of an export under way.
[[nodiscard]] Toast work_toast(QString title) {
  return Toast{
      .kind = Toast::Kind::info,
      .message = {.title = std::move(title), .body = {}, .details = {}},
      .origin = std::nullopt,
      .work = ToastWork{}};
}

[[nodiscard]] Toast written_toast(const std::filesystem::path& file,
                                  const io::FileWritten& written,
                                  const view::MemberNotes& notes) {
  // The details are closed at first: the counts show at once.
  QString body =
      QStringLiteral("Saved %1 in %2.").arg(name_of(file), folder_of(file)) +
      counted(notes.skipped.size(), QStringLiteral(" 1 station was left out."),
              QStringLiteral(" %1 stations were left out.")) +
      counted(
          notes.stand_ins.size(),
          QStringLiteral(" 1 station has predictions, not observations."),
          QStringLiteral(" %1 stations have predictions, not observations.")) +
      counted(notes.out_of_view.size(),
              QStringLiteral(" 1 station has no data in the window."),
              QStringLiteral(" %1 stations have no data in the window.")) +
      counted(notes.computed.size(),
              QStringLiteral(" 1 computed series was left out."),
              QStringLiteral(" %1 computed series were left out.")) +
      counted(notes.altered.size(),
              QStringLiteral(" 1 series has your changes."),
              QStringLiteral(" %1 series have your changes."));
  if (written.not_durable) {
    body += QStringLiteral(
        " The system could not confirm that it reached the disk.");
  }
  QStringList details = lines_of(notes.skipped, skipped_line);
  if (const QString predicted = stand_ins_line(notes);
      not predicted.isEmpty()) {
    details.push_back(predicted);
  }
  details += lines_of(notes.out_of_view, out_of_view_line);
  details += lines_of(notes.computed, [](const std::string& name) {
    return QStringLiteral("%1; not exported").arg(computed_line(name));
  });
  details += altered_lines(notes);
  details += lines_of(written.warnings, [](const io::Warning& warning) {
    return QString::fromStdString(fetch::describe(warning));
  });
  return toast(
      written.not_durable ? Toast::Kind::warning : Toast::Kind::success,
      {.title = QStringLiteral("Export finished"),
       .body = std::move(body),
       .details = details.join(u'\n')});
}

[[nodiscard]] Toast failed_toast(QString why) {
  return toast(Toast::Kind::error,
               {.title = QStringLiteral("The export failed"),
                .body = std::move(why),
                .details = {}});
}

[[nodiscard]] QString image_words(ImageExportError error) {
  using enum ImageExportError;
  switch (error) {
    case no_room:
      return QStringLiteral(
          "The page has no room for so many charts and series. Hide some "
          "series, or export a PNG image, which grows with them.");
    case paint_begin_failed:
      return QStringLiteral(
          "The image could not be made. There may not be enough memory.");
    case encode_failed:
      break;
  }
  return QStringLiteral("The image could not be turned into a file.");
}

[[nodiscard]] Toast failed_toast(const std::filesystem::path& file,
                                 const WriteError& error) {
  const auto* const from_io = std::get_if<io::Error>(&error);
  if (from_io != nullptr and io::target_refused(*from_io)) {
    return failed_toast(
        QStringLiteral("The file %1 could not be replaced. It may be open in "
                       "another program, or you may not be allowed to change "
                       "it.")
            .arg(name_of(file)));
  }
  // The body only: a WriteError is a ReadError to to_message, whose title is
  // a read's.
  return failed_toast(to_message(error).body);
}

}  // namespace

Message to_message(const view::ExportProblem& problem,
                   const view::ExportRequest& request,
                   std::span<const view::NamedStation> stations) {
  const auto* const nothing = std::get_if<view::NothingToExport>(&problem);
  return Message{
      .title = nothing != nullptr
                   ? QStringLiteral("Nothing to export")
                   : QStringLiteral("This cannot be exported as %1")
                         .arg(format_name(request)),
      .body = std::visit(ProblemWords{request, stations}, problem),
      .details = nothing != nullptr
                     ? lines_of(nothing->skipped, skipped_line).join(u'\n')
                     : QString{}};
}

QString no_snapshot(const NoSnapshot& why) {
  return std::visit(
      core::Overloaded{
          [](NothingSelected) {
            return QStringLiteral("No station is selected.");
          },
          [](view::NotReady w) {
            return w == view::NotReady::loading
                       ? QStringLiteral("The station's data are still loading.")
                       : QStringLiteral(
                             "The station has no data to export: %1.")
                             .arg(not_ready_words(w));
          },
          [](view::NoSamples) {
            return QStringLiteral("The station has no data in this range.");
          },
          [](UnitsChanging) {
            return QStringLiteral(
                "The units are changing. This takes a moment.");
          }},
      why);
}

QString skipped_line(const view::SkippedMember& member) {
  return QStringLiteral("%1: %2; not exported")
      .arg(called(member.slot, member.station), skip_words(member.why));
}

QStringList left_out_lines(const view::MemberNotes& notes) {
  return lines_of(notes.skipped,
                  [](const view::SkippedMember& member) {
                    return QStringLiteral("%1: %2").arg(
                        called(member.slot, member.station),
                        skip_words(member.why));
                  }) +
         lines_of(notes.out_of_view, out_of_view_line);
}

QString stand_ins_line(const view::MemberNotes& notes) {
  const QStringList names =
      lines_of(notes.stand_ins, [](const view::NamedMember& member) {
        return called(member.slot, member.station);
      });
  return names.isEmpty() ? QString{}
                         : QStringLiteral("Predicted, not observed: %1")
                               .arg(names.join(QStringLiteral(", ")));
}

QStringList computed_lines(const view::MemberNotes& notes) {
  return lines_of(notes.computed, computed_line);
}

QStringList altered_lines(const view::MemberNotes& notes) {
  return lines_of(notes.altered, altered_line);
}

QString not_shown_line(const view::SkippedMember& member) {
  return QStringLiteral("Not shown: %1 (%2)")
      .arg(called(member.slot, member.station), skip_words(member.why));
}

Toast exporting_toast() { return work_toast(QStringLiteral("Exporting…")); }

Toast cancelling_toast() { return work_toast(QStringLiteral("Cancelling…")); }

Toast export_toast(const std::filesystem::path& file, const Exported& written,
                   const view::MemberNotes& notes) {
  if (written) {
    return written_toast(file, *written, notes);
  }
  if (const auto* const image = std::get_if<ImageExportError>(&written.error());
      image != nullptr) {
    return failed_toast(image_words(*image));
  }
  const auto& write_error = std::get<WriteError>(written.error());
  const auto* const error = std::get_if<io::Error>(&write_error);
  if (error != nullptr and std::holds_alternative<io::Cancelled>(*error)) {
    return toast(
        Toast::Kind::info,
        {.title = QStringLiteral("Export cancelled"),
         .body =
             QStringLiteral("Nothing was written to %1.").arg(name_of(file)),
         .details = {}});
  }
  return failed_toast(file, write_error);
}

Toast not_a_file_toast() {
  return failed_toast(QStringLiteral(
      "MetOceanViewer can save only to a folder of this computer."));
}

Toast no_proposal_toast() {
  return failed_toast(QStringLiteral(
      "MetOceanViewer no longer knows what to save. Export the chart again."));
}

}  // namespace mov::app
