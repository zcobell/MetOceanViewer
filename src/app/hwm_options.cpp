// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/hwm_options.hpp"

#include <QObject>
#include <QStringList>
#include <algorithm>
#include <array>
#include <cstddef>
#include <optional>
#include <ranges>
#include <utility>
#include <variant>

#include "mov/app/hwm_breaks.hpp"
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

HwmOptions::HwmOptions(SelectedFile& selected, const SettingsStore& settings,
                       QObject* parent)
    : QObject{parent}, selected_{selected}, settings_{settings} {
  QObject::connect(&selected_, &SelectedFile::changed, this, &HwmOptions::show);
  QObject::connect(&limits_, &HwmBreaks::edited, this,
                   &HwmOptions::keep_limits);
}

HwmOptions::~HwmOptions() = default;

const view::HwmForm* HwmOptions::form() const {
  const view::AddForm* const asked = selected_.form();
  return asked != nullptr ? std::get_if<view::HwmForm>(asked) : nullptr;
}

void HwmOptions::show() {
  const view::HwmForm* const now = form();
  limits_.show(now == nullptr ? std::nullopt : std::optional{now->limits});
  Q_EMIT changed();
}

void HwmOptions::keep_limits() {
  if (const auto& limits = limits_.limits()) {
    selected_.change_form(view::HwmForm{.limits = *limits});
  }
}

QStringList HwmOptions::unitNames() {
  return to_list(mark_units | std::views::transform([](core::MarkUnit unit) {
                   return to_qstring(core::symbol(core::length_unit(unit)));
                 }));
}

int HwmOptions::unitIndex() const {
  const view::HwmForm* const now = form();
  return now == nullptr ? 0
                        : static_cast<int>(
                              std::ranges::find(mark_units, now->limits.unit) -
                              mark_units.begin());
}

void HwmOptions::chooseUnit(int row) {
  const view::HwmForm* const now = form();
  if (now == nullptr or row < 0 or
      std::cmp_greater_equal(row, mark_units.size())) {
    return;
  }
  const core::MarkUnit unit = mark_units[static_cast<std::size_t>(row)];
  if (unit != now->limits.unit) {
    selected_.change_form(
        view::hwm_form(unit, settings_.current().preferences.hwm_classes));
  }
}

}  // namespace mov::app
