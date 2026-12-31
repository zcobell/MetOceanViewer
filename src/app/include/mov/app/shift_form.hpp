// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <QString>
#include <QStringList>
#include <chrono>
#include <cstddef>
#include <expected>
#include <optional>
#include <vector>

#include "mov/app/edited_series.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/series_settings.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/view/time_amount.hpp"

namespace mov::app {

class DisplaySetting;
class LayerKey;
class ProjectLayerListModel;
class StationLayer;

/// What the "Shift…" dialog of a project layer edits (docs/phase6-design.md
/// §2.1): how far each column's values move, onto which datum, and how much
/// later every time is. Nothing changes until apply().
///
/// Heights are entered in the display units as they were at open(), anything
/// else in the series' own. A field that was not edited keeps the amount the
/// layer has, of which it shows three decimals.
///
/// Registered for QML by ui as the uncreatable type `ShiftForm`. GUI thread.
/// Not final: QML's registration derives from it.
class ShiftForm : public QObject {
  Q_OBJECT
  /// It has a layer to edit: from open() until close(), and until the layer
  /// goes.
  Q_PROPERTY(bool active READ active NOTIFY changed FINAL)
  Q_PROPERTY(QString layerName READ layerName NOTIFY changed FINAL)
  /// The layer's series, "Water level", "Wind speed", and the one edited.
  Q_PROPERTY(QStringList columnNames READ columnNames NOTIFY changed FINAL)
  Q_PROPERTY(int column READ column WRITE setColumn NOTIFY changed FINAL)
  /// The edited one as the file has it: "Water level, m above NAVD88".
  Q_PROPERTY(QString columnLine READ columnLine NOTIFY changed FINAL)
  /// The factor that its values are multiplied by before the shift, "× 1.05";
  /// empty without one. It comes from a session of MetOceanViewer 4: none is
  /// entered here.
  Q_PROPERTY(QString factor READ factor NOTIFY changed FINAL)
  /// It is a height: it can be raised, or put on another datum.
  Q_PROPERTY(bool isHeight READ isHeight NOTIFY changed FINAL)
  /// What is added to every value of it, as typed, and in which unit.
  Q_PROPERTY(QString amount READ amount WRITE setAmount NOTIFY changed FINAL)
  Q_PROPERTY(QString amountUnit READ amountUnit NOTIFY changed FINAL)
  /// How much later every value of the layer is, as typed, and in which unit,
  /// a row of laterUnitNames ("s", "min", "h", "d"). Another unit leaves the
  /// number as it is and gives it another meaning.
  Q_PROPERTY(QString later READ later WRITE setLater NOTIFY changed FINAL)
  Q_PROPERTY(
      int laterUnit READ laterUnit WRITE setLaterUnit NOTIFY changed FINAL)
  Q_PROPERTY(QStringList laterUnitNames READ laterUnitNames CONSTANT FINAL)
  /// "NAVD88"; empty when nobody says which it is.
  Q_PROPERTY(QString datumNow READ datumNow NOTIFY changed FINAL)
  /// Why the heights cannot be put on another datum; empty when they can.
  Q_PROPERTY(QString datumObstacle READ datumObstacle NOTIFY changed FINAL)
  /// The heights are put on another datum, a row of datumNames; -1 before one
  /// is chosen.
  Q_PROPERTY(bool onAnotherDatum READ onAnotherDatum WRITE setOnAnotherDatum
                 NOTIFY changed FINAL)
  Q_PROPERTY(QStringList datumNames READ datumNames NOTIFY changed FINAL)
  Q_PROPERTY(
      int datumIndex READ datumIndex WRITE setDatumIndex NOTIFY changed FINAL)
  /// "At Pensacola, the run's highest value goes from 1.82 m to 1.94 m. Every
  /// value is 1 h later."; empty while there is a problem, or without a
  /// shift.
  Q_PROPERTY(QString example READ example NOTIFY changed FINAL)
  /// Why it cannot be applied; empty when it can.
  Q_PROPERTY(QString problem READ problem NOTIFY changed FINAL)
  /// The layer has a shift, and one is entered, which removeShift takes out.
  Q_PROPERTY(bool shifted READ shifted NOTIFY changed FINAL)
  Q_PROPERTY(bool shiftEntered READ shiftEntered NOTIFY changed FINAL)

 public:
  /// Both must outlive the form.
  ShiftForm(ProjectLayerListModel& layers, const DisplaySetting& display,
            QObject* parent = nullptr);
  ShiftForm(const ShiftForm&) = delete;
  ShiftForm& operator=(const ShiftForm&) = delete;
  ShiftForm(ShiftForm&&) = delete;
  ShiftForm& operator=(ShiftForm&&) = delete;
  ~ShiftForm() override;

  /// Edits `layer`, from what it has; nothing for one that is not there or has
  /// no stations.
  Q_INVOKABLE void open(const mov::app::LayerKey& layer);
  /// Lets go of the layer.
  Q_INVOKABLE void close();
  /// Gives the layer what is entered; whether it could (problem is empty).
  Q_INVOKABLE bool apply();
  /// Takes the factor of the edited series out of the entries.
  Q_INVOKABLE void removeFactor();
  /// Takes every shift out of the entries, that of the times too. The factors
  /// stay.
  Q_INVOKABLE void removeShift();

  [[nodiscard]] bool active() const { return stations() != nullptr; }
  [[nodiscard]] QString layerName() const;
  [[nodiscard]] QStringList columnNames() const;
  [[nodiscard]] int column() const {
    return static_cast<int>(edited_.column());
  }
  void setColumn(int column);
  [[nodiscard]] QString columnLine() const;
  [[nodiscard]] QString factor() const;
  [[nodiscard]] bool isHeight() const;
  [[nodiscard]] QString amount() const;
  void setAmount(const QString& text);
  [[nodiscard]] QString amountUnit() const;
  [[nodiscard]] QString later() const { return later_.amount; }
  void setLater(const QString& text);
  [[nodiscard]] int laterUnit() const { return static_cast<int>(later_.unit); }
  void setLaterUnit(int index);
  [[nodiscard]] static QStringList laterUnitNames();
  [[nodiscard]] QString datumNow() const;
  [[nodiscard]] QString datumObstacle() const;
  [[nodiscard]] bool onAnotherDatum() const;
  void setOnAnotherDatum(bool another);
  [[nodiscard]] QStringList datumNames() const;
  [[nodiscard]] int datumIndex() const;
  void setDatumIndex(int index);
  [[nodiscard]] QString example() const;
  [[nodiscard]] QString problem() const;
  [[nodiscard]] bool shifted() const;
  [[nodiscard]] bool shiftEntered() const;

 Q_SIGNALS:
  /// Any of the above.
  void changed();

 private:
  /// What is entered for a column.
  struct Draft {
    std::optional<double> scale;
    QString amount;
    bool another;
    std::optional<core::VerticalDatum> onto;

    /// What a blank field and no other datum are: no shift.
    void unshift() {
      amount.clear();
      another = false;
      onto.reset();
    }
    [[nodiscard]] bool is_shifted() const {
      return another or not amount.isEmpty();
    }
  };
  /// What is entered for the layer's times.
  struct LaterDraft {
    QString amount{};
    view::TimeUnit unit = view::TimeUnit::hour;
    friend bool operator==(const LaterDraft&, const LaterDraft&) = default;
  };
  /// The entries as settings, or why they are none.
  using Entered = std::expected<core::SeriesSettings, QString>;

  [[nodiscard]] const StationLayer* stations() const {
    return edited_.stations();
  }
  /// The edited column's draft; null without a layer.
  [[nodiscard]] Draft* draft();
  [[nodiscard]] const Draft* draft() const;
  /// A column's meta once stated: what a shift starts from.
  [[nodiscard]] static core::SeriesMeta meta_of(const StationLayer& stations,
                                                std::size_t column);
  /// The draft that shows what column `column` has now.
  [[nodiscard]] Draft draft_of(const StationLayer& stations,
                               std::size_t column) const;
  /// The draft that shows how much later the layer is now.
  [[nodiscard]] static LaterDraft later_draft_of(const StationLayer& stations);
  [[nodiscard]] std::vector<core::VerticalDatum> datums() const;
  /// The shift that column `column`'s draft asks for.
  [[nodiscard]] std::expected<std::optional<core::ColumnShift>, QString>
  shift_of(const StationLayer& stations, std::size_t column) const;
  [[nodiscard]] std::expected<std::chrono::milliseconds, QString> later_of(
      const StationLayer& stations) const;
  [[nodiscard]] Entered entered() const;

  ProjectLayerListModel& layers_;
  const DisplaySetting& display_;
  EditedSeries edited_;
  core::UnitSystem units_ = core::UnitSystem::metric;
  /// One for each column of the layer; empty without one.
  std::vector<Draft> drafts_;
  LaterDraft later_{};
};

}  // namespace mov::app
