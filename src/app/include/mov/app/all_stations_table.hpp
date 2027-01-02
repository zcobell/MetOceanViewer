// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QAbstractListModel>
#include <QByteArray>
#include <QHash>
#include <QObject>
#include <QString>
#include <QVariant>
#include <cstddef>
#include <optional>
#include <span>
#include <variant>
#include <vector>

#include "mov/app/comparison_reason.hpp"
#include "mov/app/comparison_words.hpp"
#include "mov/app/layer_color.hpp"

namespace mov::app {

/// A station of a run in the table of all of them.
struct PairRow {
  /// Its gauge: what StationFacts has of it.
  QString gauge{};
  QString id{};
  QString token{};
  LayerColor layer_color{};
  double distance_m = 0.0;
  QString distance{};
  /// What the columns are sorted by.
  struct Measures {
    std::size_t count = 0;
    double bias = 0.0;
    double rmse = 0.0;
    std::optional<double> r_squared{};
    /// Modeled minus observed.
    std::optional<double> peak{};
    friend bool operator==(const Measures&, const Measures&) = default;
  };
  struct Numbers {
    Measures measures;
    comparison_words::MeasureTexts texts;
    /// What is to say of its peak; empty for nothing.
    QString note;
  };
  /// It is not compared yet.
  struct Waiting {};
  /// Why it has no numbers, as a sentence.
  struct Why {
    QString reason;
    /// The button beside it; both are empty for none.
    QString way_out_text{};
    WayOut way_out{};
  };
  /// In the order that they stand in.
  std::variant<Numbers, Waiting, Why> state = Waiting{};
};

/// What is said of a station that is not compared yet.
[[nodiscard]] QString waiting_words();

/// The table of all stations of a run: its rows, and the order that they are
/// shown in. In every order the stations with numbers come first, then those
/// that are not compared yet, then those with a reason.
///
/// A row's *place* is where it was given (AllStationsJob::outcomes) and stays;
/// its *row* is where it is shown. Another order is no reset: every row tells
/// that it shows something else, so the view stays where it is.
///
/// Registered for QML by ui as the uncreatable type `AllStationsTable`. GUI
/// thread. Not final: QML's registration derives from it.
class AllStationsTable : public QAbstractListModel {
  Q_OBJECT
  Q_PROPERTY(int count READ count NOTIFY countChanged FINAL)
  Q_PROPERTY(Column sortColumn READ sortColumn NOTIFY orderChanged FINAL)
  Q_PROPERTY(bool descending READ descending NOTIFY orderChanged FINAL)

 public:
  enum Role : int {
    GaugeRole = Qt::UserRole + 1,
    StationIdRole,
    /// StationFacts::token and layer_color(), for Tokens.sourceStyle.
    TokenRole,
    LayerColorRole,
    DistanceRole,
    /// It is not compared yet.
    WaitingRole,
    HasNumbersRole,
    MatchedRole,
    BiasRole,
    RmseRole,
    RSquaredRole,
    /// "−0.21 m" and "38 min late"; or "not observed" and nothing.
    PeakRole,
    PeakTimingRole,
    PeakKnownRole,
    /// What is to say of the peak, with the gauge's name: "Pensacola:
    /// Observations stop Sep 16, 05:36, before the run's highest value …".
    /// Empty for nothing.
    NoteRole,
    /// What stands in the place of the numbers: why there are none, or "…".
    ReasonRole,
    /// What the button beside the reason says; empty for none.
    WayOutRole,
    /// The row in one sentence, for a screen reader.
    SentenceRole,
  };
  /// Capitalized, as QML reads enum keys; in the order that they stand in.
  enum class Column : quint8 {
    Gauge,
    Id,
    Distance,
    Matched,
    Bias,
    Rmse,
    RSquared,
    Peak,
  };
  Q_ENUM(Column)

  explicit AllStationsTable(QObject* parent = nullptr);
  AllStationsTable(const AllStationsTable&) = delete;
  AllStationsTable& operator=(const AllStationsTable&) = delete;
  AllStationsTable(AllStationsTable&&) = delete;
  AllStationsTable& operator=(AllStationsTable&&) = delete;
  ~AllStationsTable() override;

  /// Shows `rows` in place of all others.
  void reset(std::vector<PairRow> rows);
  struct Change {
    std::size_t place;
    PairRow row;
  };
  /// Puts others at some places.
  void update(std::vector<Change> changes);

  /// Sorts by `column`; by the one it is sorted by already, the other way
  /// round. Names and distances begin with the least, measures with the most.
  Q_INVOKABLE void sortBy(mov::app::AllStationsTable::Column column);
  /// The place of `row`, -1 for none; and the row of a place.
  Q_INVOKABLE [[nodiscard]] int placeAt(int row) const;
  Q_INVOKABLE [[nodiscard]] int rowOf(int place) const;

  /// What stands in `row`; null for one that is not there.
  [[nodiscard]] const PairRow* at(int row) const noexcept;
  /// The places in the order shown.
  [[nodiscard]] std::span<const std::size_t> order() const noexcept {
    return order_;
  }
  [[nodiscard]] int count() const noexcept {
    return static_cast<int>(rows_.size());
  }
  [[nodiscard]] Column sortColumn() const noexcept { return column_; }
  [[nodiscard]] bool descending() const noexcept { return descending_; }

  [[nodiscard]] int rowCount(const QModelIndex& parent) const override;
  [[nodiscard]] QVariant data(const QModelIndex& index,
                              int role) const override;
  [[nodiscard]] QHash<int, QByteArray> roleNames() const override;

 Q_SIGNALS:
  void countChanged();
  /// The rows show others: whoever stands on a row asks for its place before,
  /// and for its row after.
  void aboutToSort();
  void sorted();
  /// sortColumn() or descending() is another.
  void orderChanged();

 private:
  /// Works the order out again and tells of every row.
  void put_in_order();

  std::vector<PairRow> rows_;
  std::vector<std::size_t> order_;
  Column column_ = Column::Rmse;
  bool descending_ = true;
};

}  // namespace mov::app
