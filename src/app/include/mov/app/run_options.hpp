// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <functional>
#include <optional>
#include <vector>

#include "mov/view/run_form.hpp"

namespace mov::app {

class AddFileListModel;
class SelectedFile;
struct AddFile;

/// What Add data's pane asks of an output of ADCIRC (docs/phase6-design.md
/// §2.1): view::RunForm, for QML. What the file says itself is shown, and not
/// asked.
///
/// The files of one run have the grid, the datum and the start in common, so
/// what the user enters for one goes to the others that ask, unless `share` is
/// off; `shareText` and `shareValues` say to which, and what. Never the station
/// file (view::with_answers_of) nor the unit of the heights.
///
/// Registered for QML by ui as the uncreatable type `RunOptions`. GUI thread.
/// Not final: QML's registration derives from it.
class RunOptions : public QObject {
  Q_OBJECT
  /// The selected file asks this. The rest means something only then.
  Q_PROPERTY(bool active READ active NOTIFY changed FINAL)
  /// "112 stations · 337 times, 30 min apart".
  Q_PROPERTY(QString facts READ facts NOTIFY changed FINAL)

  /// An ASCII output: what it holds, one of kindNames, and its station file.
  Q_PROPERTY(bool ascii READ ascii NOTIFY changed FINAL)
  Q_PROPERTY(QStringList kindNames READ kindNames NOTIFY changed FINAL)
  Q_PROPERTY(int kindIndex READ kindIndex NOTIFY changed FINAL)
  /// The name of the station file; empty while none is chosen. The hint says
  /// what it is or has; the problem why it does not do.
  Q_PROPERTY(QString stationFile READ stationFile NOTIFY changed FINAL)
  Q_PROPERTY(QString stationFileHint READ stationFileHint NOTIFY changed FINAL)
  Q_PROPERTY(
      QString stationFileProblem READ stationFileProblem NOTIFY changed FINAL)
  /// It holds heights, and does not say in which unit.
  Q_PROPERTY(bool asksUnit READ asksUnit NOTIFY changed FINAL)
  Q_PROPERTY(QStringList unitNames READ unitNames CONSTANT FINAL)
  Q_PROPERTY(int unitIndex READ unitIndex NOTIFY changed FINAL)

  /// The number of the coordinate system, as typed; where that puts the first
  /// station, or why it cannot be right.
  Q_PROPERTY(QString crs READ crs WRITE setCrs NOTIFY changed FINAL)
  Q_PROPERTY(QString crsHint READ crsHint NOTIFY changed FINAL)
  Q_PROPERTY(QString crsProblem READ crsProblem NOTIFY changed FINAL)
  /// What the user should look at in where the stations are; empty for nothing.
  Q_PROPERTY(QString placeWarning READ placeWarning NOTIFY changed FINAL)
  /// Longitude and latitude could be the other way round in the file.
  Q_PROPERTY(bool offersExchange READ offersExchange NOTIFY changed FINAL)
  Q_PROPERTY(
      bool exchanged READ exchanged WRITE setExchanged NOTIFY changed FINAL)

  /// It holds water levels. "Not stated" is the first of datumNames; -1 while
  /// the user has not answered.
  Q_PROPERTY(bool asksDatum READ asksDatum NOTIFY changed FINAL)
  Q_PROPERTY(QStringList datumNames READ datumNames CONSTANT FINAL)
  Q_PROPERTY(int datumIndex READ datumIndex NOTIFY changed FINAL)

  /// When the run started, UTC: as the file states it, or asked.
  Q_PROPERTY(bool asksStart READ asksStart NOTIFY changed FINAL)
  Q_PROPERTY(QString statedStart READ statedStart NOTIFY changed FINAL)
  Q_PROPERTY(
      QString startDate READ startDate WRITE setStartDate NOTIFY changed FINAL)
  Q_PROPERTY(
      QString startTime READ startTime WRITE setStartTime NOTIFY changed FINAL)
  /// What the data then cover, or why the start cannot be right.
  Q_PROPERTY(QString startHint READ startHint NOTIFY changed FINAL)
  Q_PROPERTY(QString startProblem READ startProblem NOTIFY changed FINAL)

  /// Another file asks too: "Use the grid, datum and start for fort.72.nc too",
  /// and what they are.
  Q_PROPERTY(bool offersShare READ offersShare NOTIFY changed FINAL)
  Q_PROPERTY(bool share READ share WRITE setShare NOTIFY changed FINAL)
  Q_PROPERTY(QString shareText READ shareText NOTIFY changed FINAL)
  Q_PROPERTY(QString shareValues READ shareValues NOTIFY changed FINAL)

 public:
  /// Both must outlive the object.
  RunOptions(AddFileListModel& files, SelectedFile& selected,
             QObject* parent = nullptr);
  RunOptions(const RunOptions&) = delete;
  RunOptions& operator=(const RunOptions&) = delete;
  RunOptions(RunOptions&&) = delete;
  RunOptions& operator=(RunOptions&&) = delete;
  ~RunOptions() override;

  Q_INVOKABLE void chooseKind(int row);
  Q_INVOKABLE void chooseUnit(int row);
  Q_INVOKABLE void chooseDatum(int row);
  /// A local file; any other URL is ignored.
  Q_INVOKABLE void chooseStationFile(const QUrl& url);

  /// `form` of a file that came, with what the user entered and shares.
  [[nodiscard]] view::RunForm shared_with(view::RunForm form) const;
  /// Gives the answers of the selected file to the others now, if they are
  /// shared: it is about to be added.
  void hand_over();
  /// The dialog closed: nothing is shared with what comes next.
  void forget();

  [[nodiscard]] bool active() const { return form() != nullptr; }
  [[nodiscard]] QString facts() const;
  [[nodiscard]] bool ascii() const { return ascii_run() != nullptr; }
  [[nodiscard]] QStringList kindNames() const;
  [[nodiscard]] int kindIndex() const;
  [[nodiscard]] QString stationFile() const;
  [[nodiscard]] QString stationFileHint() const;
  [[nodiscard]] QString stationFileProblem() const;
  [[nodiscard]] bool asksUnit() const;
  [[nodiscard]] static QStringList unitNames();
  [[nodiscard]] int unitIndex() const;
  [[nodiscard]] QString crs() const;
  void setCrs(const QString& text);
  [[nodiscard]] QString crsHint() const;
  [[nodiscard]] QString crsProblem() const;
  [[nodiscard]] QString placeWarning() const;
  [[nodiscard]] bool offersExchange() const;
  [[nodiscard]] bool exchanged() const;
  void setExchanged(bool exchanged);
  [[nodiscard]] bool asksDatum() const;
  [[nodiscard]] static QStringList datumNames();
  [[nodiscard]] int datumIndex() const;
  [[nodiscard]] bool asksStart() const;
  [[nodiscard]] QString statedStart() const;
  [[nodiscard]] QString startDate() const;
  void setStartDate(const QString& text);
  [[nodiscard]] QString startTime() const;
  void setStartTime(const QString& text);
  [[nodiscard]] QString startHint() const;
  [[nodiscard]] QString startProblem() const;
  [[nodiscard]] bool offersShare() const { return not others().empty(); }
  [[nodiscard]] bool share() const { return share_; }
  void setShare(bool share);
  [[nodiscard]] QString shareText() const;
  [[nodiscard]] QString shareValues() const;

 Q_SIGNALS:
  void changed();
  /// The other files of the run have the answers of the pane's.
  void handedOver();

 private:
  [[nodiscard]] const view::RunForm* form() const;
  [[nodiscard]] const view::AsciiRun* ascii_run() const;
  [[nodiscard]] const view::NetcdfRun* netcdf_run() const;
  /// What the reader refused of `option`; empty for nothing.
  [[nodiscard]] QString refusal(view::RunOption option) const;
  /// The user's `change` of the selected form.
  void edit(const std::function<void(view::RunForm&)>& change);
  /// The other files that ask for options of a run.
  [[nodiscard]] std::vector<const AddFile*> others() const;

  /// What of the answers the others take.
  struct Shared {
    bool datum;
    bool start;
  };
  [[nodiscard]] Shared shared_parts() const;

  AddFileListModel& files_;
  SelectedFile& selected_;
  bool share_ = true;
  /// What the user entered last, for the files that come after it.
  std::optional<view::RunAnswers> entered_;
};

}  // namespace mov::app
