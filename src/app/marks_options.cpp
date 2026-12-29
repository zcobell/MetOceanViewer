// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/marks_options.hpp"

#include <QObject>
#include <QStringList>
#include <algorithm>
#include <array>
#include <cstddef>
#include <ranges>
#include <utility>
#include <variant>

#include "mov/app/selected_file.hpp"
#include "mov/app/to_list.hpp"
#include "mov/app/to_qstring.hpp"
#include "mov/core/hwm.hpp"
#include "mov/core/units.hpp"
#include "mov/view/add_form.hpp"

namespace mov::app {

namespace {

constexpr std::array mark_units{core::MarkUnit::foot, core::MarkUnit::meter};

}  // namespace

MarksOptions::MarksOptions(SelectedFile& selected, QObject* parent)
    : QObject{parent}, selected_{selected} {
  QObject::connect(&selected_, &SelectedFile::changed, this,
                   &MarksOptions::changed);
}

MarksOptions::~MarksOptions() = default;

const view::MarksForm* MarksOptions::form() const {
  const view::AddForm* const asked = selected_.form();
  return asked != nullptr ? std::get_if<view::MarksForm>(asked) : nullptr;
}

QStringList MarksOptions::unitNames() {
  return to_list(mark_units | std::views::transform([](core::MarkUnit unit) {
                   return to_qstring(core::symbol(core::length_unit(unit)));
                 }));
}

int MarksOptions::unitIndex() const {
  const view::MarksForm* const now = form();
  return now == nullptr
             ? 0
             : static_cast<int>(std::ranges::find(mark_units, now->unit) -
                                mark_units.begin());
}

void MarksOptions::chooseUnit(int row) {
  const view::MarksForm* const now = form();
  if (now == nullptr or row < 0 or
      std::cmp_greater_equal(row, mark_units.size())) {
    return;
  }
  view::MarksForm next = *now;
  next.unit = mark_units[static_cast<std::size_t>(row)];
  selected_.change_form(next);
}

}  // namespace mov::app
