// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// What the tests of exports share: ui's image page and painter, played by a
// test, and a way to meet a save's tasks as they run.

#include <QByteArray>
#include <QCoreApplication>
#include <QRegularExpression>
#include <QSizeF>
#include <QString>
#include <QStringList>
#include <QThread>
#include <QUrl>
#include <algorithm>
#include <atomic>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <expected>
#include <filesystem>
#include <iterator>
#include <memory>
#include <new>
#include <optional>
#include <thread>
#include <utility>
#include <vector>

#include "mov/app/chart_page.hpp"
#include "mov/app/chart_picture.hpp"
#include "mov/core/skill.hpp"
#include "mov/core/stop_token.hpp"
#include "mov/test/must.hpp"
#include "mov/test/scratch_dir.hpp"
#include "mov/view/comparison.hpp"
#include "mov/view/export.hpp"

namespace mov::test::app {

[[nodiscard]] inline QUrl url_of(const std::filesystem::path& path) {
  return QUrl::fromLocalFile(QString::fromStdU16String(path.u16string()));
}
[[nodiscard]] inline std::filesystem::path path_of(const QUrl& url) {
  return std::filesystem::path{url.toLocalFile().toStdU16String()};
}

/// The cells of the CSV `file`, by line: those of its header first.
[[nodiscard]] inline std::vector<QStringList> csv_cells(
    const std::filesystem::path& file) {
  const QStringList lines =
      QString::fromStdString(mov::test::read_bytes(file))
          .split(QStringLiteral("\r\n"), Qt::SkipEmptyParts);
  std::vector<QStringList> cells;
  // A comma with an even number of quotes after it is between two cells.
  static const QRegularExpression between{
      QStringLiteral(R"re(,(?=(?:[^"]*"[^"]*")*[^"]*$))re")};
  std::ranges::transform(
      lines, std::back_inserter(cells),
      [](const QString& line) { return line.split(between); });
  return cells;
}

/// The cell of row `row`, the header not counted, in the column `name`.
[[nodiscard]] inline QString cell(const std::vector<QStringList>& lines,
                                  std::size_t row, const char* name) {
  const qsizetype column = lines.front().indexOf(QString::fromLatin1(name));
  CAPTURE(name);
  REQUIRE(column >= 0);
  REQUIRE(lines.at(row + 1).size() == lines.front().size());
  return lines.at(row + 1).at(column);
}

/// Whether the measures of row `row` are those of `on_screen`, to the last
/// digit.
[[nodiscard]] inline bool same_measures(const std::vector<QStringList>& lines,
                                        std::size_t row,
                                        const view::Compared& on_screen) {
  const core::Skill& skill = on_screen.skill;
  return cell(lines, row, "bias").toDouble() == skill.bias and
         cell(lines, row, "rmse").toDouble() == skill.rmse and
         cell(lines, row, "r_squared").toDouble() ==
             mov::test::must(skill.r_squared) and
         cell(lines, row, "matched_times").toULongLong() ==
             on_screen.matched.values().size();
}

/// ui's page and painter of images, played by a test: a page of 1,000 by 700,
/// and "bytes" that name the picture.
class FakePage {
 public:
  /// ExportServices::chart_page.
  [[nodiscard]] mov::app::ChartPageSource source() {
    return [this](view::ImageFormat format, std::size_t panes) {
      asked_for = format;
      asked_panes = panes;
      return mov::app::ChartPage{
          {.size = size,
           .dpi = 96.0,
           .text_size =
               [](const QString& text, mov::app::PictureFont) {
                 return QSizeF{7.0 * static_cast<double>(text.size()), 14.0};
               },
           .paint = [painted = painted_, fails = fails, throws = throws](
                        const mov::app::ChartPicture& picture,
                        const core::StopToken& stop)
               -> std::expected<QByteArray, mov::app::ExportError> {
             painted->on_gui_thread = QThread::currentThread() ==
                                      QCoreApplication::instance()->thread();
             ++painted->times;
             painted->texts.clear();
             std::ranges::transform(picture.texts,
                                    std::back_inserter(painted->texts),
                                    &mov::app::PictureText::text);
             if (stop.stop_requested()) {
               return std::unexpected{mov::app::export_cancelled()};
             }
             if (throws) {
               throw std::bad_alloc{};
             }
             if (fails) {
               return std::unexpected{*fails};
             }
             return bytes_of(picture);
           },
           .paint_on = format == view::ImageFormat::pdf
                           ? mov::app::PaintThread::gui
                           : mov::app::PaintThread::pool},
          size.height(),
          {}};
    };
  }
  [[nodiscard]] static QByteArray bytes_of(
      const mov::app::ChartPicture& picture) {
    return "an image of " + picture.title.toUtf8() + " with " +
           QByteArray::number(picture.legend.size()) + " series";
  }
  [[nodiscard]] int times_painted() const { return painted_->times; }
  /// The texts of the last picture. Once its export has ended.
  [[nodiscard]] const QStringList& texts() const { return painted_->texts; }
  [[nodiscard]] bool painted_on_gui_thread() const {
    return painted_->on_gui_thread;
  }

  /// What the next page is and does.
  QSizeF size{1000.0, 700.0};
  std::optional<mov::app::ImageExportError> fails;
  bool throws = false;
  /// What the last one was asked for.
  std::optional<view::ImageFormat> asked_for;
  std::size_t asked_panes = 0;

 private:
  struct Painted {
    std::atomic<int> times{0};
    std::atomic<bool> on_gui_thread{false};
    QStringList texts;
  };
  std::shared_ptr<Painted> painted_ = std::make_shared<Painted>();
};

/// Where a test meets a save's tasks: at poll `at` of their stop token, from
/// 0, the task waits for go_on(). Its polls are counted either way.
class Meeting {
 public:
  explicit Meeting(std::optional<int> at) : at_{at} {}

  /// FileSaverServices::watch_stop.
  [[nodiscard]] auto watch() const {
    return [state = state_, at = at_](core::StopToken real) {
      return core::StopToken{[state, at, real = std::move(real)] {
        if (state->polls++ == at) {
          state->arrived = true;
          while (not state->go_on) {
            std::this_thread::yield();
          }
        }
        return real.stop_requested();
      }};
    };
  }
  [[nodiscard]] int polls() const { return state_->polls; }
  [[nodiscard]] bool arrived() const { return state_->arrived; }
  void go_on() const { state_->go_on = true; }

 private:
  struct State {
    std::atomic<int> polls{0};
    std::atomic<bool> arrived{false};
    std::atomic<bool> go_on{false};
  };
  std::optional<int> at_;
  std::shared_ptr<State> state_ = std::make_shared<State>();
};

}  // namespace mov::test::app
