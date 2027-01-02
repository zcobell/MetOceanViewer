// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/providers/url.hpp"

#include <QByteArray>
#include <QString>
#include <QUrl>
#include <string>
#include <string_view>
#include <variant>

#include "mov/core/overloaded.hpp"
#include "mov/io/wire/origin.hpp"

namespace mov::providers {

namespace {

/// `text` percent-encoded but for RFC 3986's unreserved characters and those
/// of `kept`; a space is %20, never `+`.
[[nodiscard]] QByteArray encoded(std::string_view text,
                                 const QByteArray& kept) {
  return QUrl::toPercentEncoding(
      QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size())),
      kept);
}

[[nodiscard]] QUrl composed(const io::wire::Composed& c) {
  const QByteArray readable = QByteArrayLiteral(",:/");
  QByteArray url;
  url.append(io::wire::base(c.origin));
  url.append(encoded(c.path, readable));
  for (const std::string& segment : c.segments) {
    url.append('/');
    url.append(encoded(segment, {}));
  }
  char separator = '?';
  for (const io::wire::QueryParam& p : c.query) {
    url.append(separator);
    url.append(encoded(p.name, readable));
    url.append('=');
    url.append(encoded(p.value, readable));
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
