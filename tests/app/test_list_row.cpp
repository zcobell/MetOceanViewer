// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// is_row_of (mov/app/list_row.hpp): which index a list model answers, and
// that a delegate whose row is being removed does not fill the log.

#include <QAbstractListModel>
#include <QModelIndex>
#include <QStringList>
#include <QStringListModel>
#include <QVariant>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <functional>
#include <vector>

#include "mov/app/add_data.hpp"
#include "mov/app/chart.hpp"
#include "mov/app/list_row.hpp"
#include "mov/app/menu_list_model.hpp"
#include "mov/app/notification_list_model.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/series_list_model.hpp"
#include "mov/app/station_search.hpp"
#include "mov/core/time.hpp"
#include "mov/test/manual_time.hpp"
#include "mov/test/message_capture.hpp"

namespace app = mov::app;

TEST_CASE("a list's rows are its valid indices", "[app][list_row]") {
  const QStringListModel two{{QStringLiteral("a"), QStringLiteral("b")}};
  const QStringListModel other{{QStringLiteral("a")}};
  CHECK(app::is_row_of(two, two.index(0)));
  CHECK(app::is_row_of(two, two.index(1)));

  const mov::test::MessageCapture messages;
  CHECK_FALSE(app::is_row_of(two, {}));
  CHECK(messages.messages().empty());
  // Another model's row is a mistake, and is logged.
  CHECK_FALSE(app::is_row_of(two, other.index(0)));
  CHECK_FALSE(messages.messages().empty());
}

TEST_CASE("the list models answer no index without a warning",
          "[app][list_row]") {
  mov::test::ManualTime time{
      mov::core::Time{std::chrono::sys_days{std::chrono::year{2026} / 1 / 1}}};
  app::Chart chart{time, time};
  const app::AddFileListModel files;
  const app::MenuListModel menu;
  const app::NotificationListModel toasts{time};
  const app::ProjectLayerListModel layers;
  const app::SeriesListModel series{chart};
  const app::StatListModel stats;
  const app::StationListModel stations;
  const std::vector<std::reference_wrapper<const QAbstractListModel>> models{
      files, menu, toasts, layers, series, stats, stations};

  const mov::test::MessageCapture messages;
  for (const QAbstractListModel& model : models) {
    INFO(model.metaObject()->className());
    CHECK_FALSE(model.data({}, Qt::UserRole + 1).isValid());
  }
  CHECK(messages.messages().empty());
}
