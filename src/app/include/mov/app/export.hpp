// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <QtCore/QtTypes>
#include <expected>
#include <variant>
#include <vector>

#include "mov/app/chart_page.hpp"
#include "mov/app/export_source.hpp"
#include "mov/app/image_job.hpp"
#include "mov/view/export.hpp"

namespace mov::app {

class Clock;
class FileSaver;

/// What Export reads, and who saves. Each must outlive it.
struct ExportServices {
  /// Details' station (Export::Scope::Station), and the comparison.
  ExportSource station;
  ExportSource compare;
  /// The pages of images, and their painter.
  ChartPageSource chart_page;
  const Clock& clock;
  FileSaver& saver;
};

/// The Details chart or the comparison as a file: its series as data, or the
/// chart as an image. For the export dialog, in this order:
///
///   refusal(...)     for each format: why it cannot hold the chart, or ""
///   leftOut(...)     the compared stations that a file would not have
///   standIns(...)    those it has with predictions for observations
///   computed(...)    the computed series that a file would not have
///   altered(...)     the series that a file has with the user's changes
///   propose(...)     at the press: gives it to the FileSaver
///
/// What is written is the chart as it was at propose(): what the user does
/// while the save dialog is open, or while the file is written, does not reach
/// it. A chart's image is of the visible series and window, as ChartPageSource
/// gives the page then.
///
/// GUI thread. Registered for QML by ui as the uncreatable type `Export`. Not
/// final: QML's registration derives from it.
class Export : public QObject {
  Q_OBJECT

 public:
  /// What is exported: the Details chart's station, or the compared ones.
  enum class Scope : quint8 { Station, Compare };
  Q_ENUM(Scope)
  /// view::DataFormat and then view::ImageFormat, view::SeriesChoice and
  /// view::RangeChoice for QML, each in its order. An image has no choice of
  /// series and range: propose() and refusal() ignore them for one.
  enum class Format : quint8 { Csv, Imeds, StationNetcdf, Png, Pdf };
  Q_ENUM(Format)
  enum class Series : quint8 { Shown, All };
  Q_ENUM(Series)
  enum class Range : quint8 { Whole, Window };
  Q_ENUM(Range)

  explicit Export(const ExportServices& services, QObject* parent = nullptr);

  /// Why the scope as it is now cannot be exported so, in a sentence or two;
  /// empty when it can. It reads no sample. Ask again when sourceChanged says
  /// so.
  [[nodiscard]] Q_INVOKABLE QString refusal(Scope scope, Format format,
                                            Series series, Range range) const;
  /// The compared stations asked for whose data such a file would not have,
  /// each with the reason: "D Shell Beach: still loading". They include those
  /// that make refusal() refuse the file. None for a station's.
  [[nodiscard]] Q_INVOKABLE QStringList leftOut(Scope scope, Format format,
                                                Series series,
                                                Range range) const;
  /// The compared stations that such a file has with predictions where
  /// observations are asked for, in one sentence, as the toast says at the end:
  /// "Predicted, not observed: A Pensacola, C Shell Beach". Empty without one,
  /// and for a station's.
  [[nodiscard]] Q_INVOKABLE QString standIns(Scope scope, Format format,
                                             Series series, Range range) const;
  /// The series asked for that such a file would not have, as the application
  /// computes them from the file's own: "Wind speed: computed from its
  /// components". None for an image, which draws them.
  [[nodiscard]] Q_INVOKABLE QStringList computed(Scope scope, Format format,
                                                 Series series,
                                                 Range range) const;
  /// The series that such a file has otherwise than they were fetched or read,
  /// and what the user did to them: "Water level: raised 0.12 m; datum MSL
  /// stated by the user"; of a comparison with the station before it. A netCDF
  /// file says it itself; CSV and IMEDS have no place for it.
  [[nodiscard]] Q_INVOKABLE QStringList altered(Scope scope, Format format,
                                                Series series,
                                                Range range) const;
  /// Gives the chart as it is now to the FileSaver and returns where to propose
  /// the file (FileSaver::propose). Empty, with nothing taken, unless the saver
  /// is idle and refusal() is.
  [[nodiscard]] Q_INVOKABLE QUrl propose(Scope scope, Format format,
                                         Series series, Range range);

 Q_SIGNALS:
  /// What refusal(), leftOut(), standIns(), computed() and altered() say of
  /// `scope` may differ (ExportSource::on_change).
  void sourceChanged(mov::app::Export::Scope scope);

 private:
  /// Why there is no plan: the scope has nothing now, or the request cannot be
  /// carried out.
  using Refused = std::variant<NoSnapshot, view::ExportProblem>;
  /// What view::plan_export says of a scope as it is now, and the stations
  /// there, for the words.
  struct Answer {
    std::vector<view::NamedStation> stations;
    std::expected<view::ExportPlan, Refused> planned;
  };
  [[nodiscard]] const ExportSource& source(Scope scope) const noexcept;
  [[nodiscard]] Answer ask(Scope scope,
                           const view::ExportRequest& request) const;
  /// What a file of `planned` does not show by itself; of a refused one, whom
  /// it would leave out.
  [[nodiscard]] static view::MemberNotes notes_of(
      const std::expected<view::ExportPlan, Refused>& planned);
  /// The chart of `of` as it is now, to be painted. `plan` and `notes` are of
  /// its state now.
  [[nodiscard]] ImageJob chart_image(const ExportSource& of,
                                     const view::ImagePlan& plan,
                                     const view::MemberNotes& notes) const;

  ExportServices services_;
};

}  // namespace mov::app
