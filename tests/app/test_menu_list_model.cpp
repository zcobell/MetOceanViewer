// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// A Details bar menu as a list model (mov/app/menu_list_model.hpp;
// docs/gui-design.md §4.7): its roles, the filter over label, detail and
// group, the dormant rows hidden until asked, the chosen row moved without
// a reset, and a new menu clearing the filter.

#include <QByteArray>
#include <QModelIndex>
#include <QObject>
#include <QString>
#include <QStringList>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <optional>

#include "mov/app/menu_list_model.hpp"
#include "mov/view/menu_rows.hpp"

namespace {

using mov::app::MenuListModel;

mov::view::Menu sample(std::optional<std::size_t> chosen = 1) {
  return {.rows = {{.label = "Gage height",
                    .detail = "00065 · ft",
                    .group = "Water level and flow"},
                   {.label = "Discharge",
                    .detail = "00060 · ft³/s",
                    .group = "Water level and flow"},
                   {.label = "Temperature, water",
                    .detail = "00010 · °C · LB",
                    .group = "Water quality"},
                   {.label = "Turbidity",
                    .detail = "63680 · FNU",
                    .group = "Water quality",
                    .dormant = true}},
          .chosen = chosen};
}

/// Counts the emissions of `signal` of `model`.
template <class Signal>
struct Count {
  Count(const MenuListModel& model, Signal signal) {
    QObject::connect(&model, signal, &model, [this] { ++n; });
  }
  int n = 0;
};

QStringList labels(const MenuListModel& model) {
  QStringList out;
  for (int i = 0; i < model.rowCount({}); ++i) {
    out.push_back(
        model.data(model.index(i), MenuListModel::LabelRole).toString());
  }
  return out;
}

}  // namespace

TEST_CASE("a menu's rows and roles", "[app][menu-model]") {
  MenuListModel model;
  model.set_menu(sample());
  CHECK(model.total() == 4);
  CHECK(model.count() == 3);  // Turbidity is dormant
  CHECK(model.hiddenCount() == 1);
  CHECK(labels(model) ==
        QStringList{"Gage height", "Discharge", "Temperature, water"});
  const QModelIndex discharge = model.index(1);
  CHECK(model.data(discharge, MenuListModel::DetailRole) == "00060 · ft³/s");
  CHECK(model.data(discharge, MenuListModel::GroupRole) ==
        "Water level and flow");
  CHECK(model.data(discharge, MenuListModel::ChosenRole).toBool());
  CHECK(model.data(discharge, MenuListModel::RowRole).toInt() == 1);
  CHECK_FALSE(model.data(discharge, MenuListModel::DormantRole).toBool());
  CHECK_FALSE(model.data(model.index(7), MenuListModel::LabelRole).isValid());
  CHECK(model.chosenIndex() == 1);
  CHECK(model.chosenLabel() == "Discharge");
  CHECK(model.chosenDetail() == "00060 · ft³/s");
  const auto roles = model.roleNames();
  for (const char* const role :
       {"label", "detail", "group", "chosen", "row", "dormant"}) {
    CHECK(roles.values().contains(QByteArray{role}));
  }
}

TEST_CASE("a menu's filter: every word, folded, in label, detail or group",
          "[app][menu-model]") {
  MenuListModel model;
  model.set_menu(sample());
  const Count filtered{model, &MenuListModel::filterChanged};
  model.setFilter(QStringLiteral("  WATER   temp "));
  CHECK(filtered.n == 1);
  CHECK(labels(model) == QStringList{"Temperature, water"});
  CHECK(model.data(model.index(0), MenuListModel::RowRole).toInt() == 2);
  CHECK(model.chosenIndex() == -1);  // Discharge is filtered out
  // The detail is searched (the sublocation).
  model.setFilter(QStringLiteral("lb"));
  CHECK(labels(model) == QStringList{"Temperature, water"});
  model.setFilter(QStringLiteral("00060"));
  CHECK(labels(model) == QStringList{"Discharge"});
  // The group too; a typed filter shows the dormant rows.
  model.setFilter(QStringLiteral("quality"));
  CHECK(labels(model) == QStringList{"Temperature, water", "Turbidity"});
  CHECK(model.hiddenCount() == 0);
  model.setFilter(QStringLiteral("xyz"));
  CHECK(model.count() == 0);
  model.setFilter({});
  CHECK(model.count() == 3);
  model.setFilter({});
  CHECK(filtered.n == 6);
}

TEST_CASE("a menu's dormant rows, shown on request", "[app][menu-model]") {
  MenuListModel model;
  model.set_menu(sample());
  model.setShowDormant(true);
  CHECK(model.count() == 4);
  CHECK(model.hiddenCount() == 0);
  CHECK(model.data(model.index(3), MenuListModel::DormantRole).toBool());
  model.setShowDormant(false);
  CHECK(model.count() == 3);
}

TEST_CASE("a menu's chosen row moves without a reset", "[app][menu-model]") {
  MenuListModel model;
  model.set_menu(sample());
  model.setFilter(QStringLiteral("water"));
  const Count resets{model, &MenuListModel::modelReset};
  const Count changed{model, &MenuListModel::dataChanged};
  model.set_menu(sample(0));
  CHECK(resets.n == 0);
  CHECK(changed.n >= 1);
  CHECK(model.filter() == QStringLiteral("water"));
  CHECK(model.chosenLabel() == "Gage height");
  CHECK(model.data(model.index(0), MenuListModel::ChosenRole).toBool());
  // Nothing new: nothing at all.
  model.set_menu(sample(0));
  CHECK(resets.n == 0);
}

TEST_CASE("a new menu clears the filter and the dormant rows' show",
          "[app][menu-model]") {
  MenuListModel model;
  model.set_menu(sample());
  model.setFilter(QStringLiteral("gage"));
  model.setShowDormant(true);
  const Count filtered{model, &MenuListModel::filterChanged};
  model.set_menu({.rows = {{.label = "MLLW",
                            .detail = "Mean lower low water",
                            .group = "Tidal"}},
                  .chosen = std::nullopt});
  CHECK(filtered.n == 1);
  CHECK(model.filter().isEmpty());
  CHECK_FALSE(model.showDormant());
  CHECK(model.count() == 1);
  CHECK(model.chosenIndex() == -1);
  CHECK(model.chosenLabel().isEmpty());
  model.set_menu({});
  CHECK(model.total() == 0);
}

TEST_CASE("a chosen dormant row shows with the others", "[app][menu-model]") {
  MenuListModel model;
  model.set_menu(sample(3));  // Turbidity, dormant
  CHECK(model.count() == 4);
  CHECK(model.chosenIndex() == 3);
  CHECK(model.hiddenCount() == 0);
  CHECK(model.hiddenGroup().isEmpty());
  // Another chosen: it waits with the hidden rows again.
  model.set_menu(sample(0));
  CHECK(model.count() == 3);
  CHECK(model.chosenIndex() == 0);
  CHECK(model.hiddenCount() == 1);
  CHECK(model.hiddenGroup() == "Water quality");
  // While a filter shows it, the filter alone decides.
  model.setFilter(QStringLiteral("turb"));
  CHECK(model.count() == 1);
  CHECK(model.hiddenGroup().isEmpty());
}
