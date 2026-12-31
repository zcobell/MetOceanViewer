// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include <QString>
#include <catch2/catch_test_macros.hpp>

#include "mov/ui/map_graphics.hpp"

TEST_CASE("map_style_address: what follows file:// is the path itself",
          "[ui]") {
  using mov::ui::map_style_address;
  CHECK(map_style_address(QStringLiteral("/tmp/a/style.json")) ==
        QStringLiteral("file:///tmp/a/style.json"));
  // MapLibre would look for "/C:/..." behind a third slash.
  CHECK(map_style_address(QStringLiteral("C:/Users/a/style.json")) ==
        QStringLiteral("file://C:/Users/a/style.json"));
  CHECK(map_style_address(QStringLiteral("C:/Users/J\u00fcrgen B/50%.json")) ==
        QStringLiteral("file://C:/Users/J%C3%BCrgen%20B/50%25.json"));
}
