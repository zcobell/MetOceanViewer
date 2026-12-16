// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Toasts (mov/app/notification_list_model.hpp; docs/gui-design.md §4.6):
// expiry, the cap of three, sticky errors, actions with the source alive
// and gone, withdrawal, and rows QML cannot get wrong. Time is a ManualTime.

#include <QAbstractItemModel>
#include <QModelIndex>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

#include "mov/app/message.hpp"
#include "mov/app/notification_list_model.hpp"
#include "mov/app/toast.hpp"
#include "mov/test/manual_time.hpp"

namespace {

using namespace std::chrono_literals;
using mov::app::ActionId;
using mov::app::Message;
using mov::app::NotificationListModel;
using mov::app::Toast;
using mov::app::ToastAction;
using mov::app::ToastSource;
using Kind = Toast::Kind;

// 2026-12-15T00:00:00Z
constexpr mov::core::Time start{std::chrono::sys_days{
    std::chrono::year{2026} / std::chrono::December / 15}};

Toast toast(Kind kind, const QString& title,
            std::vector<ToastAction> actions = {}) {
  return Toast{.kind = kind,
               .message = Message{.title = title,
                                  .body = title + QStringLiteral(" body"),
                                  .details = {}},
               .actions = std::move(actions)};
}

/// The rows, asked as QML asks: through QAbstractItemModel.
int rows(const QAbstractItemModel& model) { return model.rowCount(); }

QStringList titles(const NotificationListModel& model) {
  QStringList out;
  for (int row = 0; row < rows(model); ++row) {
    out.push_back(model.data(model.index(row), NotificationListModel::TitleRole)
                      .toString());
  }
  return out;
}

/// Records the actions it is asked to take.
class RecordingSource final : public ToastSource {
 public:
  struct Acted {
    ActionId id;
    std::uint64_t token;
    friend bool operator==(const Acted&, const Acted&) = default;
  };
  void act(ActionId id, std::uint64_t token) override {
    acted.push_back({.id = id, .token = token});
  }
  std::vector<Acted> acted;
};

constexpr ActionId retry{1};
constexpr ActionId details{2};

}  // namespace

TEST_CASE("a toast shows its message and leaves after six seconds",
          "[app][toasts]") {
  mov::test::ManualTime time{start};
  NotificationListModel model{time};
  model.post(toast(Kind::success, QStringLiteral("Saved")));
  REQUIRE(rows(model) == 1);
  const QModelIndex row = model.index(0);
  CHECK(model.data(row, NotificationListModel::KindRole).value<Kind>() ==
        Kind::success);
  CHECK(model.data(row, NotificationListModel::BodyRole).toString() ==
        "Saved body");
  CHECK(
      model.data(row, NotificationListModel::DetailsRole).toString().isEmpty());
  CHECK(model.data(row, NotificationListModel::ActionsRole)
            .toStringList()
            .isEmpty());
  CHECK(model.data(row, Qt::DisplayRole).isNull());
  CHECK(model.roleNames().value(NotificationListModel::TitleRole) == "title");
  time.advance(NotificationListModel::lifetime - 1ms);
  CHECK(rows(model) == 1);
  time.advance(1ms);
  CHECK(rows(model) == 0);
}

TEST_CASE("an error stays until it is dismissed", "[app][toasts]") {
  mov::test::ManualTime time{start};
  NotificationListModel model{time};
  model.post(toast(Kind::error, QStringLiteral("Failed")));
  time.advance(1h);
  REQUIRE(rows(model) == 1);
  CHECK(time.active_timers() == 0);
  model.dismiss(0);
  CHECK(rows(model) == 0);
}

TEST_CASE("three toasts show at once; the next waits for a free row",
          "[app][toasts]") {
  mov::test::ManualTime time{start};
  NotificationListModel model{time};
  model.post(toast(Kind::error, QStringLiteral("a")));
  model.post(toast(Kind::info, QStringLiteral("b")));
  model.post(toast(Kind::warning, QStringLiteral("c")));
  model.post(toast(Kind::info, QStringLiteral("d")));
  model.post(toast(Kind::info, QStringLiteral("e")));
  CHECK(titles(model) == QStringList{"a", "b", "c"});
  CHECK(model.waiting() == 2);

  time.advance(3s);
  model.dismiss(0);  // the sticky error
  CHECK(titles(model) == QStringList{"b", "c", "d"});
  CHECK(model.waiting() == 1);

  // b and c leave six seconds after they were shown, and e takes a row;
  // d's six seconds started when it was shown, not when it was posted.
  time.advance(3s);
  CHECK(titles(model) == QStringList{"d", "e"});
  time.advance(3s);
  CHECK(titles(model) == QStringList{"e"});
  time.advance(3s);
  CHECK(rows(model) == 0);
  CHECK(model.waiting() == 0);
}

TEST_CASE("an action goes to its source with its token, and closes the toast",
          "[app][toasts]") {
  mov::test::ManualTime time{start};
  NotificationListModel model{time};
  RecordingSource source;
  model.post(toast(Kind::warning, QStringLiteral("Refresh failed"),
                   {ToastAction{.label = QStringLiteral("Retry"),
                                .source = &source,
                                .id = retry,
                                .token = 7},
                    ToastAction{.label = QStringLiteral("Details"),
                                .source = &source,
                                .id = details,
                                .token = 7}}));
  CHECK(model.data(model.index(0), NotificationListModel::ActionsRole)
            .toStringList() == QStringList{"Retry", "Details"});
  model.act(0, 1);
  CHECK(source.acted ==
        std::vector{RecordingSource::Acted{.id = details, .token = 7}});
  CHECK(rows(model) == 0);
}

TEST_CASE("an action whose source is gone only closes the toast",
          "[app][toasts]") {
  mov::test::ManualTime time{start};
  NotificationListModel model{time};
  auto source = std::make_unique<RecordingSource>();
  model.post(toast(Kind::info, QStringLiteral("Update available"),
                   {ToastAction{.label = QStringLiteral("Download"),
                                .source = source.get(),
                                .id = retry,
                                .token = 1}}));
  source.reset();
  model.act(0, 0);
  CHECK(rows(model) == 0);
}

TEST_CASE("a source withdraws the toasts of a superseded request",
          "[app][toasts]") {
  mov::test::ManualTime time{start};
  NotificationListModel model{time};
  RecordingSource source;
  RecordingSource other;
  const auto about = [](RecordingSource& s, std::uint64_t token) {
    return std::vector{ToastAction{.label = QStringLiteral("Retry"),
                                   .source = &s,
                                   .id = retry,
                                   .token = token}};
  };
  model.post(toast(Kind::error, QStringLiteral("old 1"), about(source, 1)));
  model.post(toast(Kind::error, QStringLiteral("other 1"), about(other, 1)));
  model.post(toast(Kind::error, QStringLiteral("old 2"), about(source, 1)));
  model.post(
      toast(Kind::error, QStringLiteral("waiting old"), about(source, 1)));
  model.post(toast(Kind::error, QStringLiteral("new"), about(source, 2)));
  REQUIRE(model.waiting() == 2);

  source.withdraw(1);
  CHECK(titles(model) == QStringList{"other 1", "new"});
  CHECK(model.waiting() == 0);
  CHECK(source.acted.empty());
}

TEST_CASE("rows and actions out of range are ignored", "[app][toasts]") {
  mov::test::ManualTime time{start};
  NotificationListModel model{time};
  RecordingSource source;
  model.post(toast(Kind::error, QStringLiteral("a"),
                   {ToastAction{.label = QStringLiteral("Retry"),
                                .source = &source,
                                .id = retry,
                                .token = 0}}));
  model.dismiss(-1);
  model.dismiss(1);
  model.act(1, 0);
  model.act(-1, 0);
  model.act(0, 1);
  model.act(0, -1);
  CHECK(rows(model) == 1);
  CHECK(source.acted.empty());
  CHECK(model.data(model.index(1), NotificationListModel::TitleRole).isNull());
  CHECK(model.rowCount(model.index(0)) == 0);  // a list: no children
}

TEST_CASE("a source may post a toast from its action", "[app][toasts]") {
  mov::test::ManualTime time{start};
  NotificationListModel model{time};

  class Reposting final : public ToastSource {
   public:
    explicit Reposting(NotificationListModel& m) : model_{&m} {}
    void act(ActionId /*id*/, std::uint64_t token) override {
      model_->post(Toast{.kind = Kind::info,
                         .message = Message{.title = QStringLiteral("again"),
                                            .body = {},
                                            .details = {}},
                         .actions = {ToastAction{.label = QStringLiteral("x"),
                                                 .source = this,
                                                 .id = retry,
                                                 .token = token + 1}}});
    }

   private:
    NotificationListModel* model_;
  };
  Reposting source{model};
  model.post(toast(Kind::error, QStringLiteral("first"),
                   {ToastAction{.label = QStringLiteral("Retry"),
                                .source = &source,
                                .id = retry,
                                .token = 0}}));
  model.act(0, 0);
  CHECK(titles(model) == QStringList{"again"});
}
