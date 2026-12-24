// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/mapbox_token_check.hpp"

#include <QByteArray>
#include <QByteArrayView>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QJsonValue>
#include <QLatin1StringView>

namespace mov::app {

bool mapbox_error_body(QByteArrayView content_type, QByteArrayView body) {
  // The media type, without its parameters ("; charset=utf-8").
  const qsizetype semicolon = content_type.indexOf(';');
  const QByteArrayView media =
      (semicolon < 0 ? content_type : content_type.first(semicolon)).trimmed();
  if (QLatin1StringView{media}.compare(QLatin1StringView{"application/json"},
                                       Qt::CaseInsensitive) != 0 or
      body.size() > mapbox_error_body_limit) {
    return false;
  }
  QJsonParseError error{};
  const QJsonDocument document =
      QJsonDocument::fromJson(body.toByteArray(), &error);
  return error.error == QJsonParseError::NoError and document.isObject() and
         document.object().value(QLatin1StringView{"message"}).isString();
}

}  // namespace mov::app
