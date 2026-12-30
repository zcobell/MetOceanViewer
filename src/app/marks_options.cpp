// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/marks_options.hpp"

#include <QObject>
#include <QStringList>
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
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
#include "mov/view/class_limits.hpp"
#include "mov/view/settings.hpp"

namespace mov::app {

namespace {

constexpr std::array mark_units{core::MarkUnit::foot, core::MarkUnit::meter};

}  // namespace

MarksOptions::MarksOptions(SelectedFile& selected,
                           const SettingsStore& settings, QObject* parent)
    : QObject{parent}, selected_{selected}, settings_{settings} {
  QObject::connect(&selected_, &SelectedFile::changed, this,
                   &MarksOptions::show_limits);
  QObject::connect(&selected_, &SelectedFile::changed, this,
                   &MarksOptions::changed);
  QObject::connect(&limits_, &MarkBreaks::edited, this,
                   &MarksOptions::keep_classes);
}

MarksOptions::~MarksOptions() = default;

const view::MarksForm* MarksOptions::form() const {
  const view::AddForm* const asked = selected_.form();
  return asked != nullptr ? std::get_if<view::MarksForm>(asked) : nullptr;
}

core::ErrorClasses MarksOptions::of_new_layers(core::MarkUnit unit) const {
  return settings_.current().preferences.mark_classes.for_unit(unit);
}

void MarksOptions::show_limits() {
  const view::MarksForm* const now = form();
  const std::optional<std::uint64_t> file = selected_.key();
  if (now == nullptr or not file) {
    shown_.reset();
    limits_.show(std::nullopt);
    return;
  }
  const Shown wanted{.file = *file, .unit = now->unit};
  if (shown_ == wanted) {
    return;
  }
  shown_ = wanted;
  const bool lacks_classes = not now->classes;
  limits_.show(view::limits_of(now->classes.value_or(of_new_layers(now->unit)),
                               now->unit));
  if (lacks_classes) {
    keep_classes();
  }
}

void MarksOptions::keep_classes() {
  if (const view::MarksForm* const now = form()) {
    view::MarksForm next = *now;
    next.classes = limits_.classes();
    selected_.change_form(next);
  }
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
  const core::MarkUnit unit = mark_units[static_cast<std::size_t>(row)];
  if (unit != now->unit) {
    selected_.change_form(
        view::MarksForm{.unit = unit, .classes = of_new_layers(unit)});
  }
}

}  // namespace mov::app
