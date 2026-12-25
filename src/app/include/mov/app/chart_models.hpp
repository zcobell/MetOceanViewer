// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QAbstractListModel>
#include <QByteArray>
#include <QHash>
#include <QList>
#include <QModelIndex>
#include <QObject>
#include <QVariant>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "mov/app/chart_drawing.hpp"
#include "mov/app/chart_letters.hpp"
#include "mov/app/chart_readout.hpp"

/// The list models of a ChartSurface (docs/chart-design.md §6.1).
namespace mov::app {

/// A list whose rows its owner replaces as a whole, in three steps. A
/// ChartSurface takes each step over all of its models and properties
/// together:
///
/// 1. `stage(rows)` compares the rows with the ones shown and announces what
///    is about to be inserted or removed;
/// 2. `commit()` swaps the rows in and signals nothing;
/// 3. `announce()` says what was inserted, removed or changed.
///
/// So whatever a slot reads, in this model or in another of the surface, is
/// the old frame before the commits and the new one after them, never a mix.
/// It is a pane's delegate that needs this: made inside the panes'
/// rowsInserted, it reads the ticks and the readout at once.
///
/// The price is a rule on the order. Between its commit and its announce a
/// model has rows that it has not yet said are new, and a view attached then
/// would insert them twice. So **a model whose delegates show other models is
/// announced after those**: the panes last.
///
/// The signals are the least that turn the old rows into the new ones when a
/// frame adds or drops one run of neighbouring rows: those rows, then
/// dataChanged for the cells that differ. Rows that stay keep their
/// delegates.
///
/// An owner whose models are read apart may take the steps on one model after
/// the other (ui::LineFeeder).
///
/// GUI thread. Not registered: QML sees the models derived from it.
class ChartListModel : public QAbstractListModel {
  Q_OBJECT

 public:
  struct Row {
    /// What the row is about: a row that stays keeps its key, a time tick its
    /// time. Rows whose position is their identity (value ticks) share one.
    std::size_t key;
    /// One value per role, in the roles' order.
    std::vector<QVariant> cells;
    friend bool operator==(const Row&, const Row&) = default;
  };

  ChartListModel(const ChartListModel&) = delete;
  ChartListModel& operator=(const ChartListModel&) = delete;
  ChartListModel(ChartListModel&&) = delete;
  ChartListModel& operator=(ChartListModel&&) = delete;
  ~ChartListModel() override;

  void stage(std::vector<Row> next);
  void commit() noexcept;
  void announce();

  [[nodiscard]] int rowCount(const QModelIndex& parent) const override;
  [[nodiscard]] QVariant data(const QModelIndex& index,
                              int role) const override;
  [[nodiscard]] QHash<int, QByteArray> roleNames() const override;

 protected:
  /// `roles` are the names of roles first_role, first_role + 1, ..., one per
  /// cell.
  ChartListModel(QList<QByteArray> roles, QObject* parent);

  static constexpr int first_role = Qt::UserRole + 1;

 private:
  enum class Resize : std::uint8_t { none, insert, remove };
  struct CellsChanged {
    int row;
    QList<int> roles;
  };

  /// The roles in which two rows differ.
  [[nodiscard]] static QList<int> changed_roles(const Row& was, const Row& is);

  QList<QByteArray> roles_;
  std::vector<Row> rows_;
  /// Staged and not yet committed.
  std::vector<Row> next_;
  Resize resize_ = Resize::none;
  std::vector<CellsChanged> changed_;
};

/// The time axis' ticks. Registered for QML by ui as the uncreatable type
/// `TimeTickListModel`; not final, since that derives from it.
class TimeTickListModel : public ChartListModel {
  Q_OBJECT

 public:
  enum Role : int {
    /// Pixels from the plot area's left edge.
    XRole = first_role,
    /// The label; QML's role name is `label`.
    TextRole,
    /// It names a day, a month or a year: semibold. QML's name is
    /// `namesDate`.
    NamesDateRole,
  };

  explicit TimeTickListModel(QObject* parent = nullptr);
  ~TimeTickListModel() override;

  [[nodiscard]] static std::vector<Row> rows(
      std::span<const TimeTickMark> ticks);
};

/// One pane's value ticks: its labels and gridlines. Registered as
/// `ValueTickListModel`.
class ValueTickListModel : public ChartListModel {
  Q_OBJECT

 public:
  enum Role : int {
    /// Pixels from the pane's top.
    YRole = first_role,
    /// QML's role name is `label`.
    TextRole,
    /// The zero line of a pane of differences. QML's name is `zeroLine`.
    ZeroLineRole,
  };

  explicit ValueTickListModel(QObject* parent = nullptr);
  ~ValueTickListModel() override;

  [[nodiscard]] static std::vector<Row> rows(
      std::span<const ValueTickMark> ticks);
};

/// The panes, top to bottom. Registered as `PaneListModel`.
class PaneListModel : public ChartListModel {
  Q_OBJECT

 public:
  enum Role : int {
    /// "Water level", "Residual".
    TitleRole = first_role,
    /// "m above MLLW", "m"; empty without a unit.
    UnitRole,
    /// Whether it is the content's first pane, which a heading of the content's
    /// first series names (PaneDrawing::leads_content). Not the row: hidden
    /// series can leave another pane at the top. QML's name is
    /// `leadsContent`.
    LeadsContentRole,
    /// The pane's ValueTickListModel*. The same object as long as the pane
    /// stays. QML's name is `valueTicks`.
    ValueTicksRole,
    /// What a pane with nothing drawn in the window says in its middle
    /// (PaneDrawing::empty_text); else empty. QML's name is `emptyText`.
    EmptyTextRole,
  };

  explicit PaneListModel(QObject* parent = nullptr);
  ~PaneListModel() override;

  /// `value_ticks` holds one model per pane key.
  [[nodiscard]] static std::vector<Row> rows(
      std::span<const PaneDrawing> panes,
      std::span<ValueTickListModel* const> value_ticks);
};

/// The letters at the lines' ends, in compare: one row per LineLetter, none in
/// Details. A letter stands in its pane's column, right of the plot.
/// Registered as `LetterListModel`.
class LetterListModel : public ChartListModel {
  Q_OBJECT

 public:
  enum Role : int {
    /// The pane it is in, a row of PaneListModel. QML's names are `pane`,
    /// `swatch` and `letter`, the last two as PaneSeries'.
    PaneRole = first_role,
    SwatchRole,
    LetterRole,
    /// The disc's centre, in pixels from the pane's top. QML's name is
    /// `discY`.
    DiscYRole,
    /// Whether a leader joins the line's end to the disc, and where in the
    /// plot it begins. QML's names are `leaderShown`, `leaderX` and `leaderY`.
    LeaderShownRole,
    LeaderXRole,
    LeaderYRole,
  };

  explicit LetterListModel(QObject* parent = nullptr);
  ~LetterListModel() override;

  [[nodiscard]] static std::vector<Row> rows(
      std::span<const LineLetter> letters);
};

/// One row per series of the chart, hidden ones too: the legend lists them
/// all, the readout card those `drawn`. A move of the crosshair changes the
/// cells it changes and no row. Registered as `ReadoutListModel`.
class ReadoutListModel : public ChartListModel {
  Q_OBJECT

 public:
  /// ReadoutState for QML, which can name only the enums of a type it knows.
  enum State : int { None, Value, Missing, Dry, NoSample };
  Q_ENUM(State)
  [[nodiscard]] static State state_of(ReadoutState state);

  enum Role : int {
    /// QML's names are `label`, `swatch`, `letter`, `predicted`, and so on:
    /// the role's, unless said otherwise. `swatch`, `letter` and `predicted`
    /// are as PaneSeries'.
    LabelRole = first_role,
    SwatchRole,
    LetterRole,
    PredictedRole,
    /// Not hidden by the user. QML's name is `seriesVisible`.
    VisibleRole,
    DrawnRole,
    /// A State. QML's name is `valueState`: an Item has a `state` of its own.
    StateRole,
    /// ReadoutRow::text. QML's name is `valueText`.
    TextRole,
    /// The dot at the crosshair: whether there is one, the pane it is in (a
    /// row of PaneListModel), and where. QML's names are `dotShown`,
    /// `dotPane`, `dotX` and `dotY`.
    DotShownRole,
    DotPaneRole,
    DotXRole,
    DotYRole,
  };

  explicit ReadoutListModel(QObject* parent = nullptr);
  ~ReadoutListModel() override;

  [[nodiscard]] static std::vector<Row> rows(
      std::span<const ReadoutRow> readout);
};

}  // namespace mov::app
