// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/ui/map_graphics.hpp"

#include <qopengl.h>
#include <rhi/qrhi.h>

#include <QByteArray>
#include <QMapLibre/Utils>
#include <QOffscreenSurface>
#include <QOpenGLContext>
#include <QOpenGLFunctions>
#include <QQuickWindow>
#include <QString>
#include <QUrl>
#include <optional>
#include <utility>

namespace mov::ui {

namespace {

// What MapLibre's shaders need: their version, and a uniform block.
constexpr const char* probe_shader = R"(#version 300 es
precision highp float;
layout (std140) uniform Drawable { mat4 matrix; };
layout (location = 0) in vec2 position;
void main() { gl_Position = matrix * vec4(position, 0.0, 1.0); }
)";

[[nodiscard]] bool compiles(QOpenGLFunctions& gl, const char* source) {
  const GLuint shader = gl.glCreateShader(GL_VERTEX_SHADER);
  gl.glShaderSource(shader, 1, &source, nullptr);
  gl.glCompileShader(shader);
  GLint compiled = GL_FALSE;
  gl.glGetShaderiv(shader, GL_COMPILE_STATUS, &compiled);
  gl.glDeleteShader(shader);
  return compiled == GL_TRUE;
}

[[nodiscard]] QString gl_string(QOpenGLFunctions& gl, GLenum name) {
  const GLubyte* const text = gl.glGetString(name);
  return text == nullptr
             ? QString{}
             // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
             : QString::fromUtf8(reinterpret_cast<const char*>(text));
}

}  // namespace

std::optional<QString> map_graphics_problem() {
  if (QMapLibre::supportedRendererType() != QMapLibre::OpenGL) {
    return std::nullopt;
  }
  QOffscreenSurface surface;
  surface.create();
  QOpenGLContext context;
  if (not context.create() or not context.makeCurrent(&surface)) {
    return QStringLiteral(
        "The map needs OpenGL, which this computer's graphics driver does not "
        "offer. Installing the graphics card maker's driver may help.");
  }
  QOpenGLFunctions& gl = *context.functions();
  // The version too: a driver may compile the shaders and still lack the
  // functions of OpenGL 3.0 that MapLibre calls without asking.
  const bool draws = context.format().version() >= std::pair{3, 0} and
                     compiles(gl, probe_shader);
  const QString renderer = gl_string(gl, GL_RENDERER);
  const QString version = gl_string(gl, GL_VERSION);
  context.doneCurrent();
  if (draws) {
    return std::nullopt;
  }
  return QStringLiteral(
             "The map needs OpenGL 3.0 with the shaders of OpenGL ES 3.0, "
             "which "
             "this computer's graphics driver does not offer (%1, OpenGL %2). "
             "Installing the graphics card maker's driver may help.")
      .arg(renderer, version);
}

QString graphics_description(const QQuickWindow& window) {
  const QRhi* const rhi = window.rhi();
  if (rhi == nullptr) {
    return QStringLiteral("none yet");
  }
  return QString::fromUtf8(rhi->backendName()) + QStringLiteral(": ") +
         QString::fromUtf8(rhi->driverInfo().deviceName);
}

QString map_style_address(const QString& path) {
  return QStringLiteral("file://") +
         QString::fromLatin1(QUrl::toPercentEncoding(path, "/:"));
}

}  // namespace mov::ui
