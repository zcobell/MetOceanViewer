// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Qt Graphs on Qt Quick's software renderer (quick_main.cpp), as the qt-label
// QML tests run it: P8 of docs/chart-design.md's C1. The rendering facts:
// test_graphs_facts.cpp (label gui).

#include <QtGraphs/QXYSeries>

#include <QColor>
#include <QImage>
#include <QList>
#include <QMetaEnum>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSGRendererInterface>
#include <QString>
#include <catch2/catch_test_macros.hpp>
#include <string>

#include "graphs_probe.hpp"
#include "mov/test/message_capture.hpp"
#include "mov/test/quick_harness.hpp"

namespace g = mov::test::graphs;

TEST_CASE("A GraphsView draws its lines on the software renderer",
          "[graphs]") {
  // P8. It loads with no QML warning (the harness fails on one), renders
  // frames and draws a line through the Shape's software renderer; its
  // axis line, ticks and grid are shader effects the software renderer
  // does not draw, which the chart does not use. So the qt-label tests may
  // load Qt Graphs. On Linux's offscreen platform Qt logs "QRhiGles2: Failed
  // to create temporary context" and "Failed to create context" while it
  // loads (Qt messages, not QML warnings; their source was not found).
  const mov::test::MessageCapture messages;
  mov::test::QuickHarness harness;
  // Qt Graphs' own text items (test_graphs_facts.cpp, P7).
  harness.expect_non_plain_text();
  QQuickItem& graphs = g::load_probe(harness);
  REQUIRE(harness.window().rendererInterface()->graphicsApi() ==
          QSGRendererInterface::Software);
  g::FrameCounter frames{harness.window()};
  REQUIRE(frames.wait(3));
  QXYSeries& line = g::add_line(graphs, harness.root());
  line.replace(g::flat_line(2.0));
  REQUIRE(frames.wait(2));

  const QList<QQuickItem*> shapes = g::shapes_under(graphs);
  REQUIRE(shapes.size() == 1);
  const QMetaObject& shape_meta = *shapes.front()->metaObject();
  const QMetaEnum renderers =
      shape_meta.enumerator(shape_meta.indexOfEnumerator("RendererType"));
  CHECK(QString::fromLatin1(renderers.valueToKey(
            shapes.front()->property("rendererType").toULongLong())) ==
        u"SoftwareRenderer");

  const QImage image = harness.window().grabWindow();
  CHECK(g::shows(image, g::to_pixel(graphs, 500.0, 2.0),
                 harness.root().property("lineColor").value<QColor>()));
  for (const std::string& message : messages.messages()) {
    UNSCOPED_INFO("Qt message: " << message);
  }
}
