// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Qt Graphs on Qt Quick's software renderer (quick_main.cpp), as the qt-label
// QML tests run it: P8 of docs/chart-design.md's C1. The rendering facts:
// test_graphs_facts.cpp (label gui).

#include <QColor>
#include <QImage>
#include <QList>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSGRendererInterface>
#include <QString>
#include <QtGraphs/QXYSeries>
#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <string>
#include <string_view>

#include "graphs_probe.hpp"
#include "mov/test/message_capture.hpp"
#include "mov/test/quick_harness.hpp"

namespace g = mov::test::graphs;

namespace {

// The Qt messages Qt Graphs' load may log on the software renderer: on
// Linux's offscreen platform, the RHI's GL probe (Qt messages, not QML
// warnings; their source was not found). Possibly none elsewhere.
constexpr std::array<std::string_view, 2> allowed_messages{
    "QRhiGles2: Failed to create temporary context",
    "QRhiGles2: Failed to create context",
};

bool allowed(std::string_view message) {
  return std::ranges::any_of(
      allowed_messages, [message](std::string_view a) { return message == a; });
}

}  // namespace

TEST_CASE("A GraphsView draws its lines on the software renderer", "[graphs]") {
  // P8. It loads with no QML warning (the harness fails on one) and no Qt
  // message outside allowed_messages, renders frames and draws a line
  // through the Shape's software renderer; its axis line, ticks and grid are
  // shader effects the software renderer does not draw, which the chart
  // does not use. So the qt-label tests may load Qt Graphs. Run on Linux
  // only so far: macOS and Windows first answer it in their CI.
  const mov::test::MessageCapture messages;
  mov::test::QuickHarness harness;
  // Qt Graphs' own text items (test_graphs_facts.cpp, P7).
  harness.expect_non_plain_text();
  QQuickItem& graphs = g::load_probe(harness);
  REQUIRE(harness.window().rendererInterface()->graphicsApi() ==
          QSGRendererInterface::Software);
  g::FrameCounter frames{harness.window()};
  REQUIRE(frames.drive(3));
  QXYSeries& line = g::add_line(graphs, harness.root());
  line.replace(g::flat_line(2.0));
  REQUIRE(frames.drive(2));

  const QList<QQuickItem*> shapes = g::shapes_under(graphs);
  REQUIRE(shapes.size() == 1);
  CHECK(g::enum_key(*shapes.front(), "RendererType", "rendererType") ==
        u"SoftwareRenderer");

  const QImage image = harness.window().grabWindow();
  CHECK(g::shows(image, g::to_pixel(graphs, 500.0, 2.0),
                 harness.root().property("lineColor").value<QColor>()));
  for (const std::string& message : messages.messages()) {
    INFO("Qt message: " << message);
    CHECK(allowed(message));
  }
}
