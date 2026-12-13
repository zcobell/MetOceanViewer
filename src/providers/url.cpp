// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/providers/url.hpp"

#include <QByteArray>
#include <QString>
#include <QUrl>
#include <string_view>
#include <variant>

#include "mov/core/overloaded.hpp"
#include "mov/io/wire/origin.hpp"

namespace mov::providers {

namespace {

[[nodiscard]] QByteArray encoded(std::string_view text) {
  return QUrl::toPercentEncoding(
      QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size())),
      QByteArrayLiteral(",:/"));
}

[[nodiscard]] QUrl composed(const io::wire::Composed& c) {
  QByteArray url;
  url.append(io::wire::base(c.origin));
  url.append(encoded(c.path));
  char separator = '?';
  for (const io::wire::QueryParam& p : c.query) {
    url.append(separator);
    url.append(encoded(p.name));
    url.append('=');
    url.append(encoded(p.value));
    separator = '&';
  }
  return QUrl::fromEncoded(url, QUrl::StrictMode);
}

}  // namespace

QUrl to_qurl(const io::wire::Target& target) {
  return std::visit(
      core::Overloaded{[](const io::wire::Composed& c) { return composed(c); },
                       [](const io::wire::Verbatim& v) {
                         return QUrl::fromEncoded(
                             QByteArray::fromStdString(v.url()),
                             QUrl::StrictMode);
                       }},
      target);
}

}  // namespace mov::providers
