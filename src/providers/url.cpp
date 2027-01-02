// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/providers/url.hpp"

#include <QByteArray>
#include <QByteArrayList>
#include <QUrl>
#include <algorithm>
#include <iterator>
#include <string_view>
#include <variant>

#include "mov/core/overloaded.hpp"
#include "mov/fetch/spec/wire.hpp"
#include "mov/io/wire/origin.hpp"

namespace mov::providers {

namespace {

/// `text`, byte by byte, percent-encoded but for RFC 3986's unreserved
/// characters and those of `kept`; a space is %20, never `+`. Not by way of a
/// QString, in which a byte that is not UTF-8 would become another character.
[[nodiscard]] QByteArray encoded(std::string_view text,
                                 const QByteArray& kept) {
  return QByteArray::fromRawData(text.data(),
                                 static_cast<qsizetype>(text.size()))
      .toPercentEncoding(kept);
}

[[nodiscard]] QUrl composed(const io::wire::Composed& c) {
  const QByteArray readable = QByteArrayLiteral(",:/");
  QByteArray url;
  url.append(io::wire::base(c.origin));
  url.append(encoded(c.path, readable));
  for (const io::wire::PathSegment& segment : c.segments) {
    url.append('/');
    url.append(encoded(segment.text(), {}));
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

QByteArray to_form_body(const fetch::Form& form) {
  QByteArrayList fields;
  fields.reserve(static_cast<qsizetype>(form.size()));
  std::ranges::transform(
      form, std::back_inserter(fields), [](const fetch::FormField& field) {
        return encoded(field.name, {}) + '=' + encoded(field.value, {});
      });
  return fields.join('&');
}

}  // namespace mov::providers
