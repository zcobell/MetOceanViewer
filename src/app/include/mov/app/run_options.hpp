// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <QVariant>
#include <functional>
#include <utility>
#include <vector>

#include "mov/app/clock.hpp"
#include "mov/view/run_answers.hpp"
#include "mov/view/run_form.hpp"
#include "mov/view/run_sharing.hpp"

namespace mov::app {

class AddFileListModel;
class SelectedFile;
struct AddFile;

/// What Add data's pane asks of an output of ADCIRC (docs/phase6-design.md
/// §2.1): view::RunForm, for QML. What the file says itself is shown, and not
/// asked.
///
/// The files of one run have the grid, the units, the datum and the start in
/// common, so what the user enters for one goes to the others that ask, unless
/// `share` is off; `shareText` and `shareValues` say to which, and what. Never
/// the station file (view::with_answers_of), and never to a file that says it
/// itself or whose session does (AddFile::seed): of such a file the others get
/// what the user added, as the datum, which MetOceanViewer 4 did not know.
///
/// Registered for QML by ui as the uncreatable type `RunOptions`. GUI thread.
/// Not final: QML's registration derives from it.
class RunOptions : public QObject {
  Q_OBJECT
  /// The selected file asks this. The rest means something only then.
  Q_PROPERTY(bool active READ active NOTIFY changed FINAL)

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
  /// The units that the run was in, which such a file does not say: one of
  /// unitsNames, -1 while nobody can say.
  Q_PROPERTY(QStringList unitsNames READ unitsNames CONSTANT FINAL)
  Q_PROPERTY(int unitsIndex READ unitsIndex NOTIFY changed FINAL)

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

  /// A session of MetOceanViewer 4 drew the run earlier or later, and what that
  /// was for is asked (view::ImportedShift): one of shiftNames, each with when
  /// the run then starts; -1 while the user has not answered.
  Q_PROPERTY(bool asksShift READ asksShift NOTIFY changed FINAL)
  Q_PROPERTY(QString shiftQuestion READ shiftQuestion NOTIFY changed FINAL)
  Q_PROPERTY(QStringList shiftNames READ shiftNames CONSTANT FINAL)
  Q_PROPERTY(QStringList shiftHints READ shiftHints NOTIFY changed FINAL)
  Q_PROPERTY(int shiftIndex READ shiftIndex NOTIFY changed FINAL)

  /// Another file asks something of this too: "Use the grid, datum and start
  /// for fort.72.nc too", and what the user said of them here.
  Q_PROPERTY(bool offersShare READ offersShare NOTIFY changed FINAL)
  Q_PROPERTY(bool share READ share WRITE setShare NOTIFY changed FINAL)
  Q_PROPERTY(QString shareText READ shareText NOTIFY changed FINAL)
  Q_PROPERTY(QString shareValues READ shareValues NOTIFY changed FINAL)

 public:
  /// All must outlive the object.
  RunOptions(AddFileListModel& files, SelectedFile& selected,
             const Clock& clock, QObject* parent = nullptr);
  RunOptions(const RunOptions&) = delete;
  RunOptions& operator=(const RunOptions&) = delete;
  RunOptions(RunOptions&&) = delete;
  RunOptions& operator=(RunOptions&&) = delete;
  ~RunOptions() override;

  Q_INVOKABLE void chooseKind(int row);
  Q_INVOKABLE void chooseUnits(int row);
  Q_INVOKABLE void chooseDatum(int row);
  Q_INVOKABLE void chooseShift(int row);
  /// A local file; any other URL is ignored.
  Q_INVOKABLE void chooseStationFile(const QUrl& url);

  /// For the calendar of startDate, whose days are numbers, days since
  /// 1970-01-01, all of them in UTC: the day that the text names, undefined
  /// when it names none; the text of a day, as startDate takes it; and today,
  /// which moves with the clock, so read it as the calendar opens.
  Q_INVOKABLE [[nodiscard]] QVariant startDay() const;
  Q_INVOKABLE [[nodiscard]] static QString dayText(int day);
  Q_INVOKABLE [[nodiscard]] int today() const;

  /// What the form of a file that comes starts with, and that form with what
  /// the user entered and shares (view::RunSharing).
  [[nodiscard]] view::RunAnswers proposed() const {
    return sharing_.proposed();
  }
  [[nodiscard]] view::RunForm shared_with(const view::RunForm& form) const {
    return sharing_.shared_with(form);
  }
  /// `file` is read with what its form has.
  void added(const AddFile& file);
  /// The dialog closed: nothing is shared with what comes next.
  void closed();

  [[nodiscard]] bool active() const { return form() != nullptr; }
  [[nodiscard]] bool ascii() const { return ascii_run() != nullptr; }
  [[nodiscard]] QStringList kindNames() const;
  [[nodiscard]] int kindIndex() const;
  [[nodiscard]] QString stationFile() const;
  [[nodiscard]] QString stationFileHint() const;
  [[nodiscard]] QString stationFileProblem() const;
  [[nodiscard]] static QStringList unitsNames();
  [[nodiscard]] int unitsIndex() const;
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
  [[nodiscard]] bool asksShift() const;
  [[nodiscard]] QString shiftQuestion() const;
  [[nodiscard]] static QStringList shiftNames();
  [[nodiscard]] QStringList shiftHints() const;
  [[nodiscard]] int shiftIndex() const;
  [[nodiscard]] bool offersShare() const { return not shared_parts().empty(); }
  [[nodiscard]] bool share() const { return sharing_.on(); }
  void setShare(bool share);
  [[nodiscard]] QString shareText() const;
  [[nodiscard]] QString shareValues() const;

 Q_SIGNALS:
  void changed();

 private:
  [[nodiscard]] const view::RunForm* form() const;
  /// The shift that is asked about, or null.
  [[nodiscard]] const view::ImportedShift* asked_shift() const;
  [[nodiscard]] const view::AsciiRun* ascii_run() const;
  /// The last answer of where its stations are, which can be of an earlier
  /// question: null before the first.
  [[nodiscard]] const view::PlaceAnswer* last_places() const;
  /// What the reader refused of the answer to `question`; empty for nothing.
  [[nodiscard]] QString refusal(view::RunQuestion question) const;
  /// The user's `change` of the selected form, which goes to the others at once
  /// if it is of the run and is shared.
  void edit(const std::function<void(view::RunForm&)>& change);
  /// `form` becomes the selected file's, and what was answered in it the
  /// others': one change of the list, however many they are.
  void hand_over(const view::RunForm& form);
  /// Whether `file` is another one of the run of the selected one.
  [[nodiscard]] bool is_other(const AddFile& file) const;
  [[nodiscard]] std::vector<const AddFile*> others() const;
  /// What both this file and another one ask, and that one does not say.
  [[nodiscard]] std::vector<view::RunQuestion> shared_parts() const;

  AddFileListModel& files_;
  SelectedFile& selected_;
  const Clock& clock_;
  view::RunSharing sharing_;
};

}  // namespace mov::app
