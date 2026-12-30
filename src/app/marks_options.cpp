// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/marks_options.hpp"

#include <QObject>
#include <QStringList>
#include <algorithm>
#include <array>
#include <cstddef>
#include <optional>
#include <ranges>
#include <utility>
#include <variant>

#include "mov/app/mark_breaks.hpp"
#include "mov/app/selected_file.hpp"
#include "mov/app/settings_store.hpp"
#include "mov/app/to_list.hpp"
#include "mov/app/to_qstring.hpp"
#include "mov/core/hwm.hpp"
#include "mov/core/units.hpp"
#include "mov/view/add_form.hpp"
#include "mov/view/settings.hpp"

namespace mov::app {

namespace {

constexpr std::array mark_units{core::MarkUnit::foot, core::MarkUnit::meter};

}  // namespace

MarksOptions::MarksOptions(SelectedFile& selected,
                           const SettingsStore& settings, QObject* parent)
    : QObject{parent}, selected_{selected}, settings_{settings} {
  QObject::connect(&selected_, &SelectedFile::changed, this,
                   &MarksOptions::show);
  QObject::connect(&limits_, &MarkBreaks::edited, this,
                   &MarksOptions::keep_limits);
}

MarksOptions::~MarksOptions() = default;

const view::MarksForm* MarksOptions::form() const {
  const view::AddForm* const asked = selected_.form();
  return asked != nullptr ? std::get_if<view::MarksForm>(asked) : nullptr;
}

void MarksOptions::show() {
  const view::MarksForm* const now = form();
  limits_.show(now == nullptr ? std::nullopt : std::optional{now->limits});
  Q_EMIT changed();
}

void MarksOptions::keep_limits() {
  if (const auto& limits = limits_.limits()) {
    selected_.change_form(view::MarksForm{.limits = *limits});
  }
}

QStringList MarksOptions::unitNames() {
  return to_list(mark_units | std::views::transform([](core::MarkUnit unit) {
                   return to_qstring(core::symbol(core::length_unit(unit)));
                 }));
}

int MarksOptions::unitIndex() const {
  const view::MarksForm* const now = form();
  return now == nullptr ? 0
                        : static_cast<int>(
                              std::ranges::find(mark_units, now->limits.unit) -
                              mark_units.begin());
}

void MarksOptions::chooseUnit(int row) {
  const view::MarksForm* const now = form();
  if (now == nullptr or row < 0 or
      std::cmp_greater_equal(row, mark_units.size())) {
    return;
  }
  const core::MarkUnit unit = mark_units[static_cast<std::size_t>(row)];
  if (unit != now->limits.unit) {
    selected_.change_form(
        view::marks_form(unit, settings_.current().preferences.mark_classes));
  }
}

}  // namespace mov::app
