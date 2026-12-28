// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Toasts (mov/app/notification_list_model.hpp; docs/gui-design.md §4.6):
// expiry, the cap of three, sticky errors, actions with the source alive
// and gone, withdrawal, coalescing of like toasts, and rows QML cannot get
// wrong. Time is a ManualTime.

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
#include <optional>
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
using mov::app::RequestGeneration;
using mov::app::Toast;
using mov::app::ToastAction;
using mov::app::ToastOrigin;
using mov::app::ToastSource;
using Kind = Toast::Kind;

// 2026-12-15T00:00:00Z
constexpr mov::core::Time start{std::chrono::sys_days{
    std::chrono::year{2026} / std::chrono::December / 15}};

Toast toast(Kind kind, const QString& title) {
  return Toast{.kind = kind,
               .message = Message{.title = title,
                                  .body = title + QStringLiteral(" body"),
                                  .details = {}},
               .origin = std::nullopt};
}

/// A toast about request `generation` of `source`, with `actions`.
Toast toast_from(ToastSource& source, std::uint64_t generation, Kind kind,
                 const QString& title, std::vector<ToastAction> actions = {}) {
  Toast t = toast(kind, title);
  t.origin = ToastOrigin{.source = &source,
                         .generation = RequestGeneration{generation},
                         .actions = std::move(actions)};
  return t;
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
    RequestGeneration generation;
    friend bool operator==(const Acted&, const Acted&) = default;
  };
  void act(ActionId id, RequestGeneration generation) override {
    acted.push_back({.id = id, .generation = generation});
  }
  std::vector<Acted> acted;
};

constexpr ActionId retry{1};
constexpr ActionId details{2};

std::vector<ToastAction> retry_action() {
  return {ToastAction{.label = QStringLiteral("Retry"), .id = retry}};
}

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

TEST_CASE("an action goes to its source with its generation", "[app][toasts]") {
  mov::test::ManualTime time{start};
  NotificationListModel model{time};
  RecordingSource source;
  model.post(toast_from(
      source, 7, Kind::warning, QStringLiteral("Refresh failed"),
      {ToastAction{.label = QStringLiteral("Retry"), .id = retry},
       ToastAction{.label = QStringLiteral("Details"), .id = details}}));
  CHECK(model.data(model.index(0), NotificationListModel::ActionsRole)
            .toStringList() == QStringList{"Retry", "Details"});
  model.act(0, 1);
  CHECK(source.acted ==
        std::vector{RecordingSource::Acted{
            .id = details, .generation = RequestGeneration{7}}});
}

TEST_CASE("an action closes its toast", "[app][toasts]") {
  mov::test::ManualTime time{start};
  NotificationListModel model{time};
  RecordingSource source;
  model.post(toast_from(source, 1, Kind::error, QStringLiteral("Failed"),
                        retry_action()));
  model.act(0, 0);
  CHECK(rows(model) == 0);
}

TEST_CASE("an action whose source is gone only closes the toast",
          "[app][toasts]") {
  mov::test::ManualTime time{start};
  NotificationListModel model{time};
  auto source = std::make_unique<RecordingSource>();
  model.post(toast_from(*source, 1, Kind::info,
                        QStringLiteral("Update available"), retry_action()));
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
  const auto post = [&](RecordingSource& s, std::uint64_t generation,
                        const char* title) {
    model.post(toast_from(s, generation, Kind::error, QString::fromUtf8(title),
                          retry_action()));
  };
  post(source, 1, "old 1");
  post(other, 1, "other 1");
  post(source, 1, "old 2");
  post(source, 1, "waiting old");
  post(source, 2, "new");
  REQUIRE(model.waiting() == 2);

  source.withdraw(RequestGeneration{1});
  CHECK(titles(model) == QStringList{"other 1", "new"});
  CHECK(model.waiting() == 0);
  CHECK(source.acted.empty());
}

TEST_CASE("a toast without actions can still be withdrawn", "[app][toasts]") {
  mov::test::ManualTime time{start};
  NotificationListModel model{time};
  RecordingSource source;
  model.post(toast_from(source, 3, Kind::info, QStringLiteral("Loading")));
  model.post(toast(Kind::info, QStringLiteral("no origin")));
  source.withdraw(RequestGeneration{3});
  CHECK(titles(model) == QStringList{"no origin"});
}

TEST_CASE("a toast like one still waiting is not queued twice",
          "[app][toasts]") {
  mov::test::ManualTime time{start};
  NotificationListModel model{time};
  for (const char* title : {"a", "b", "c", "d", "d", "e"}) {
    model.post(toast(Kind::error, QString::fromUtf8(title)));
  }
  CHECK(model.waiting() == 2);  // d once, then e
  model.dismiss(0);
  model.dismiss(0);
  CHECK(titles(model) == QStringList{"c", "d", "e"});
}

TEST_CASE("a waiting toast is replaced by a like one, keeping its place",
          "[app][toasts]") {
  mov::test::ManualTime time{start};
  NotificationListModel model{time};
  RecordingSource old_source;
  RecordingSource new_source;
  for (const char* title : {"a", "b", "c"}) {
    model.post(toast(Kind::error, QString::fromUtf8(title)));
  }
  model.post(toast_from(old_source, 1, Kind::error, QStringLiteral("d"),
                        retry_action()));
  model.post(toast(Kind::error, QStringLiteral("e")));
  model.post(toast_from(new_source, 5, Kind::error, QStringLiteral("d"),
                        retry_action()));
  CHECK(model.waiting() == 2);
  model.dismiss(0);
  CHECK(titles(model) == QStringList{"b", "c", "d"});
  model.act(2, 0);  // the later toast's origin answers
  CHECK(old_source.acted.empty());
  CHECK(new_source.acted ==
        std::vector{RecordingSource::Acted{
            .id = retry, .generation = RequestGeneration{5}}});
}

TEST_CASE("a toast that differs from the waiting ones is queued",
          "[app][toasts]") {
  mov::test::ManualTime time{start};
  NotificationListModel model{time};
  for (const char* title : {"a", "b", "c", "d"}) {
    model.post(toast(Kind::error, QString::fromUtf8(title)));
  }
  model.post(toast(Kind::warning, QStringLiteral("d")));  // another kind
  Toast other_body = toast(Kind::error, QStringLiteral("d"));
  other_body.message.body = QStringLiteral("something else");
  model.post(other_body);
  CHECK(model.waiting() == 3);
}

TEST_CASE("rows and actions out of range are ignored", "[app][toasts]") {
  mov::test::ManualTime time{start};
  NotificationListModel model{time};
  RecordingSource source;
  model.post(
      toast_from(source, 0, Kind::error, QStringLiteral("a"), retry_action()));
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
    void act(ActionId /*id*/, RequestGeneration generation) override {
      model_->post(toast_from(*this, generation.value + 1, Kind::info,
                              QStringLiteral("again"), retry_action()));
    }

   private:
    NotificationListModel* model_;
  };
  Reposting source{model};
  model.post(toast_from(source, 0, Kind::error, QStringLiteral("first"),
                        retry_action()));
  model.act(0, 0);
  CHECK(titles(model) == QStringList{"again"});
}

TEST_CASE("a progress toast stays, updates in place, then leaves as done",
          "[app][toasts]") {
  mov::test::ManualTime time{start};
  NotificationListModel model{time};
  RecordingSource source;
  Toast reading = toast_from(source, 4, Kind::info, QStringLiteral("Reading"),
                             retry_action());
  reading.work = mov::app::ToastWork{
      .progress = mov::app::ToastProgress{.done = 1, .total = 4}};
  model.post(reading);
  REQUIRE(rows(model) == 1);
  const auto progress = [&model] {
    return model.data(model.index(0), NotificationListModel::ProgressRole);
  };
  CHECK(model.roleNames().value(NotificationListModel::ProgressRole) ==
        "progress");
  CHECK(progress() == 0.25);
  // Under way, it does not leave on its own.
  time.advance(NotificationListModel::lifetime * 3);
  REQUIRE(rows(model) == 1);

  // Updated in place: the same row, its data changed.
  int changed = 0;
  QObject::connect(&model, &QAbstractItemModel::dataChanged,
                   [&changed] { ++changed; });
  int inserted = 0;
  QObject::connect(&model, &QAbstractItemModel::rowsInserted,
                   [&inserted] { ++inserted; });
  reading.work = mov::app::ToastWork{
      .progress = mov::app::ToastProgress{.done = 3, .total = 4}};
  CHECK(model.update(reading));
  CHECK(changed == 1);
  CHECK(inserted == 0);
  CHECK(progress() == 0.75);

  // Done: no progress, and it leaves after its lifetime from now.
  const Toast done =
      toast_from(source, 4, Kind::success, QStringLiteral("Added"));
  CHECK(model.update(done));
  CHECK(titles(model) == QStringList{QStringLiteral("Added")});
  CHECK_FALSE(progress().isValid());
  time.advance(NotificationListModel::lifetime - 1ms);
  CHECK(rows(model) == 1);
  time.advance(1ms);
  CHECK(rows(model) == 0);
}

TEST_CASE("an update replaces a toast shown or waiting, never a closed one",
          "[app][toasts]") {
  mov::test::ManualTime time{start};
  NotificationListModel model{time};
  RecordingSource source;
  // None about the request (never posted, or closed): nothing changes.
  CHECK_FALSE(
      model.update(toast_from(source, 1, Kind::info, QStringLiteral("One"))));
  CHECK(rows(model) == 0);
  model.post(toast_from(source, 1, Kind::info, QStringLiteral("One")));
  model.dismiss(0);
  CHECK_FALSE(
      model.update(toast_from(source, 1, Kind::info, QStringLiteral("One"))));
  CHECK(rows(model) == 0);
  // Waiting behind three: updated where it waits.
  model.post(toast(Kind::error, QStringLiteral("A")));
  model.post(toast(Kind::error, QStringLiteral("B")));
  model.post(toast(Kind::error, QStringLiteral("C")));
  model.post(toast_from(source, 2, Kind::info, QStringLiteral("Two")));
  REQUIRE(model.waiting() == 1);
  CHECK(model.update(
      toast_from(source, 2, Kind::info, QStringLiteral("Two again"))));
  CHECK(model.waiting() == 1);
  model.dismiss(1);
  CHECK(titles(model).contains(QStringLiteral("Two again")));
}

TEST_CASE("a toast of work whose extent is unknown stays, without a fraction",
          "[app][toasts]") {
  mov::test::ManualTime time{start};
  NotificationListModel model{time};
  RecordingSource source;
  Toast exporting = toast_from(source, 1, Kind::info,
                               QStringLiteral("Exporting"), retry_action());
  exporting.work = mov::app::ToastWork{};
  model.post(exporting);
  time.advance(NotificationListModel::lifetime * 3);
  REQUIRE(rows(model) == 1);
  CHECK_FALSE(model.data(model.index(0), NotificationListModel::ProgressRole)
                  .isValid());
}
