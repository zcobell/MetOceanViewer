// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/export.hpp"

#include <QObject>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <algorithm>
#include <expected>
#include <iterator>
#include <optional>
#include <ranges>
#include <utility>
#include <variant>
#include <vector>

#include "mov/app/chart.hpp"
#include "mov/app/chart_page.hpp"
#include "mov/app/chart_picture.hpp"
#include "mov/app/export_source.hpp"
#include "mov/app/export_words.hpp"
#include "mov/app/file_saver.hpp"
#include "mov/app/image_job.hpp"
#include "mov/app/message.hpp"
#include "mov/core/filter_map.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/view/export.hpp"
#include "mov/view/viewport.hpp"

namespace mov::app {

namespace {

[[nodiscard]] view::SeriesChoice to_view(Export::Series series) noexcept {
  switch (series) {
    case Export::Series::Shown:
      return view::SeriesChoice::shown;
    case Export::Series::All:
      break;
  }
  return view::SeriesChoice::all;
}

[[nodiscard]] view::RangeChoice to_view(Export::Range range) noexcept {
  switch (range) {
    case Export::Range::Whole:
      return view::RangeChoice::whole;
    case Export::Range::Window:
      break;
  }
  return view::RangeChoice::window;
}

[[nodiscard]] view::ExportRequest request_of(Export::Format format,
                                             Export::Series series,
                                             Export::Range range) noexcept {
  const auto data = [&](view::DataFormat of) -> view::ExportRequest {
    return view::DataExport{
        .format = of, .series = to_view(series), .range = to_view(range)};
  };
  switch (format) {
    case Export::Format::Csv:
      return data(view::DataFormat::csv);
    case Export::Format::Imeds:
      return data(view::DataFormat::imeds);
    case Export::Format::StationNetcdf:
      return data(view::DataFormat::station_netcdf);
    case Export::Format::Png:
      return view::ImageExport{.format = view::ImageFormat::png};
    case Export::Format::Pdf:
      break;
  }
  return view::ImageExport{.format = view::ImageFormat::pdf};
}

[[nodiscard]] std::vector<view::NamedStation> stations_in(
    const view::ExportSnapshot& snapshot) {
  const auto named = [](const view::CompareMember& member) {
    return std::visit(
        core::Overloaded{
            [](const view::WaitingMember& m) { return m.station; },
            [](const view::ReadyMember& m) { return m.station.named(); }},
        member.state);
  };
  return std::visit(
      core::Overloaded{
          [](const view::DetailsSnapshot& s) {
            return core::to_vector(
                view::stations_of(s) |
                std::views::transform(
                    [](const view::ExportStation& e) { return e.named(); }));
          },
          [&named](const view::CompareSnapshot& s) {
            return core::filter_map(s.members, [&named](const auto& member) {
              return member.transform(named);
            });
          }},
      snapshot);
}

}  // namespace

Export::Export(ExportServices services, QObject* parent)
    : QObject{parent}, services_{std::move(services)} {
  for (const Scope scope : {Scope::Station, Scope::Compare}) {
    source(scope).on_change(this,
                            [this, scope] { Q_EMIT sourceChanged(scope); });
  }
}

const ExportSource& Export::source(Scope scope) const noexcept {
  switch (scope) {
    case Scope::Station:
      return services_.station;
    case Scope::Compare:
      break;
  }
  return services_.compare;
}

Export::Answer Export::ask(Scope scope,
                           const view::ExportRequest& request) const {
  const std::expected<view::ExportSnapshot, NoSnapshot> snapshot =
      source(scope).snapshot();
  if (not snapshot) {
    return {.stations = {},
            .planned = std::unexpected{Refused{snapshot.error()}}};
  }
  return {.stations = stations_in(*snapshot),
          .planned = view::plan_export(request, *snapshot)
                         .transform_error([](view::ExportProblem problem) {
                           return Refused{std::move(problem)};
                         })};
}

view::MemberNotes Export::notes_of(
    std::expected<view::ExportPlan, Refused> planned) {
  // Moved, never copied: GCC 14 reports the kind of a skipped member's
  // quantity as read uninitialized when a copy of the vector throws
  // (-Wmaybe-uninitialized, a false alarm).
  if (planned) {
    return std::move(*planned).notes();
  }
  auto* const problem = std::get_if<view::ExportProblem>(&planned.error());
  auto* const nothing = problem != nullptr
                            ? std::get_if<view::NothingToExport>(problem)
                            : nullptr;
  return {.skipped = nothing != nullptr ? std::move(nothing->skipped)
                                        : std::vector<view::SkippedMember>{},
          .stand_ins = {},
          .out_of_view = {},
          .computed = {},
          .altered = {}};
}

QString Export::refusal(Scope scope, Format format, Series series,
                        Range range) const {
  const view::ExportRequest request = request_of(format, series, range);
  const Answer answer = ask(scope, request);
  if (answer.planned) {
    return {};
  }
  return std::visit(
      core::Overloaded{
          [](const NoSnapshot& why) { return no_snapshot(why); },
          [&](const view::ExportProblem& problem) {
            return to_message(problem, request, answer.stations).body;
          }},
      answer.planned.error());
}

QStringList Export::leftOut(Scope scope, Format format, Series series,
                            Range range) const {
  return left_out_lines(
      notes_of(ask(scope, request_of(format, series, range)).planned));
}

QString Export::standIns(Scope scope, Format format, Series series,
                         Range range) const {
  return stand_ins_line(
      notes_of(ask(scope, request_of(format, series, range)).planned));
}

QStringList Export::computed(Scope scope, Format format, Series series,
                             Range range) const {
  return computed_lines(
      notes_of(ask(scope, request_of(format, series, range)).planned));
}

QStringList Export::altered(Scope scope, Format format, Series series,
                            Range range) const {
  return altered_lines(
      notes_of(ask(scope, request_of(format, series, range)).planned));
}

QUrl Export::propose(Scope scope, Format format, Series series, Range range) {
  if (not services_.saver.idle()) {
    return {};  // before the work
  }
  auto planned = ask(scope, request_of(format, series, range)).planned;
  if (not planned) {
    return {};
  }
  using Content = decltype(FileToSave::content);
  return services_.saver.propose(
      {.file_name = planned->file_name(),
       .content = std::visit(
           core::Overloaded{
               [](const view::DataPlan& data) -> Content { return data; },
               [&](const view::ImagePlan& image) -> Content {
                 return chart_image(source(scope), image, planned->notes());
               }},
           planned->task()),
       .notes = std::move(*planned).notes()});
}

ImageJob Export::chart_image(const ExportSource& of,
                             const view::ImagePlan& plan,
                             const view::MemberNotes& notes) const {
  const ChartPage page =
      services_.chart_page(plan.format(), picture_panes(of.chart));
  PictureInputs inputs =
      picture_inputs(of.chart,
                     // The plan's window is the chart's, read a moment ago.
                     of.chart.viewport().value_or(
                         view::Viewport::make(plan.window(), std::nullopt)),
                     of.words(), page, services_.clock.now());
  // Whoever gets the image has neither the dialog nor the toast.
  std::ranges::transform(notes.skipped, std::back_inserter(inputs.title_lines),
                         not_shown_line);
  return chart_job(std::move(inputs), page);
}

}  // namespace mov::app
