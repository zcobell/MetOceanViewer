// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/export_words.hpp"

#include <QString>
#include <QStringList>
#include <algorithm>
#include <filesystem>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <variant>

#include "mov/app/message.hpp"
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
    case members_left_out:
      return QStringLiteral("None of the stations has data ready to export.");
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
    return nothing_words(e.why, *request_);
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

[[nodiscard]] QStringList skipped_lines(
    std::span<const view::SkippedMember> skipped) {
  QStringList lines;
  for (const view::SkippedMember& member : skipped) {
    lines.push_back(skipped_line(member));
  }
  return lines;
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
    case unlisted:
      break;
  }
  return QStringLiteral("its network's station list is not loaded");
}

[[nodiscard]] QString sits_out_words(const view::SitsOut& why) {
  return std::visit(core::Overloaded{[](view::NoObservations) {
                                       return QStringLiteral("no observations");
                                     },
                                     [](view::NoPredictions) {
                                       return QStringLiteral("no predictions");
                                     },
                                     [](view::ResidualUndefined) {
                                       return QStringLiteral("no residual");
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

[[nodiscard]] Toast written_toast(
    const std::filesystem::path& file, const io::FileWritten& written,
    std::span<const view::SkippedMember> skipped) {
  QString body =
      QStringLiteral("Saved %1 in %2.").arg(name_of(file), folder_of(file));
  if (not skipped.empty()) {
    // The details are closed at first: this much shows at once.
    body += skipped.size() == 1
                ? QStringLiteral(" 1 station was left out.")
                : QStringLiteral(" %1 stations were left out.")
                      .arg(static_cast<qulonglong>(skipped.size()));
  }
  if (written.not_durable) {
    body += QStringLiteral(
        " The system could not confirm that it reached the disk.");
  }
  QStringList details = skipped_lines(skipped);
  for (const io::Warning& warning : written.warnings) {
    details.push_back(QString::fromStdString(fetch::describe(warning)));
  }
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
  return Message{.title = nothing != nullptr
                              ? QStringLiteral("Nothing to export")
                              : QStringLiteral("This cannot be exported as %1")
                                    .arg(format_name(request)),
                 .body = std::visit(ProblemWords{request, stations}, problem),
                 .details = nothing != nullptr
                                ? skipped_lines(nothing->skipped).join(u'\n')
                                : QString{}};
}

QString skipped_line(const view::SkippedMember& member) {
  const view::NamedStation& station = member.station;
  const QString name =
      station.name.empty() ? id_of(station.id) : shown(station.name.view());
  const QString why = std::visit(
      core::Overloaded{[](view::NotReady w) { return not_ready_words(w); },
                       [](const view::SitsOut& w) { return sits_out_words(w); },
                       [](view::NoSamples) {
                         return QStringLiteral("no data in the range");
                       }},
      member.why);
  return QStringLiteral("%1 %2: %3; not exported")
      .arg(letter(member.slot), name, why);
}

Toast exporting_toast() { return work_toast(QStringLiteral("Exporting…")); }

Toast cancelling_toast() { return work_toast(QStringLiteral("Cancelling…")); }

Toast export_toast(const std::filesystem::path& file, const Exported& written,
                   std::span<const view::SkippedMember> skipped) {
  if (written) {
    return written_toast(file, *written, skipped);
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
