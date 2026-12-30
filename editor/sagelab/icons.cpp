// SPDX-License-Identifier: MPL-2.0
#include "icons.hpp"
#include "theme.hpp"
#include <QFontDatabase>
#include <QFontMetrics>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QRadialGradient>
#include <algorithm>
#include <cmath>
#include <utility>

namespace lab {
namespace {
// Codepoints from the pinned Lucide font's CSS.
char16_t codepoint(Glyph glyph) {
    switch (glyph) {
    case Glyph::Scene: return 0xe2d0; // boxes
    case Glyph::Entity: return 0xe061; // box
    case Glyph::Mesh: return 0xe192; // triangle
    case Glyph::Material: return 0xe076; // circle
    case Glyph::Texture: return 0xe0f6; // image
    case Glyph::Shader: return 0xe093; // code
    case Glyph::Search: return 0xe151; // search
    case Glyph::Plus: return 0xe13d; // plus
    case Glyph::Duplicate: return 0xe3fd; // copy-plus
    case Glyph::Trash: return 0xe18e; // trash-2
    case Glyph::Refresh: return 0xe145; // refresh-cw
    case Glyph::Capture: return 0xe064; // camera
    case Glyph::Select: return 0xe1c3; // mouse-pointer-2
    case Glyph::Move: return 0xe121; // move
    case Glyph::Rotate: return 0xe2ea; // rotate-3d
    case Glyph::Scale: return 0xe2ec; // scaling
    case Glyph::Brush: return 0xe2e7; // paintbrush
    case Glyph::Grid: return 0xe0e9; // grid-3x3
    case Glyph::List: return 0xe106; // list
    case Glyph::Undo: return 0xe2a1; // undo-2
    case Glyph::Redo: return 0xe2a0; // redo-2
    case Glyph::Reset: return 0xe148; // rotate-ccw
    case Glyph::Copy: return 0xe09e; // copy
    case Glyph::Clear: return 0xe28f; // eraser
    case Glyph::Info: return 0xe0f9; // info
    case Glyph::Warning: return 0xe193; // triangle-alert
    case Glyph::Error: return 0xe127; // octagon-alert
    case Glyph::Layout: return 0xe1c1; // layout-dashboard
    case Glyph::LookDev: return 0xe040; // aperture
    case Glyph::Sculpt: return 0xe4b3; // shapes
    case Glyph::Gpu: return 0xe0a9; // cpu
    case Glyph::Float: return 0xe438; // panel-top-open
    case Glyph::Close: return 0xe1b2; // x
    case Glyph::Check: return 0xe06c; // check
    case Glyph::Symmetry: return 0xe35e; // flip-horizontal-2
    case Glyph::Stats: return 0xe038; // activity
    case Glyph::Frame: return 0xe257; // scan
    case Glyph::Folder: return 0xe0d7; // folder
    case Glyph::Link: return 0xe102; // link
    case Glyph::More: return 0xe0b6; // ellipsis
    case Glyph::World: return 0xe0e8; // globe
    case Glyph::Raise: return 0xe231; // mountain
    case Glyph::Flatten: return 0xe278; // align-vertical-justify-end
    case Glyph::ClearFoliage: return 0xe2de; // leaf
    case Glyph::AddFoliage: return 0xe2f5; // trees
    case Glyph::PaintBiome: return 0xe2d4; // flower-2
    case Glyph::Focus: return 0xe29e; // focus
    }
    return 0;
}

QFont iconFont(int size) {
    static const auto family = [] {
        const auto id = QFontDatabase::addApplicationFont(":/lab-fonts/Lucide/font/lucide.ttf");
        return QFontDatabase::applicationFontFamilies(id).value(0);
    }();
    QFont font(family);
    font.setPixelSize(size);
    font.setStyleStrategy(QFont::NoFontMerging);
    return font;
}
} // namespace

QPixmap pixmap(Glyph glyph, const QColor& color, int size, qreal dpr) {
    QPixmap pm(QSize(size, size) * dpr);
    pm.setDevicePixelRatio(dpr);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    p.setFont(iconFont(size));
    p.setPen(color);
    p.drawText(QRect(0, 0, size, size), Qt::AlignCenter, QString(QChar(codepoint(glyph))));
    return pm;
}

bool iconFontHasGlyph(Glyph glyph) {
    return QFontMetrics(iconFont(20)).inFont(QChar(codepoint(glyph)));
}

QIcon icon(Glyph glyph, const QColor& color) {
    QIcon result;
    for (int size : {16, 20, 24, 32})
        for (qreal dpr : {1.0, 2.0}) result.addPixmap(pixmap(glyph, color, size, dpr));
    return result;
}

QIcon icon(Glyph glyph) {
    QIcon result;
    for (int size : {16, 20, 24, 32}) {
        for (qreal dpr : {1.0, 2.0}) {
            result.addPixmap(pixmap(glyph, QColor(0xb9bdc6), size, dpr), QIcon::Normal, QIcon::Off);
            result.addPixmap(pixmap(glyph, Qt::white, size, dpr), QIcon::Active, QIcon::Off);
            result.addPixmap(pixmap(glyph, Qt::white, size, dpr), QIcon::Normal, QIcon::On);
            result.addPixmap(pixmap(glyph, Qt::white, size, dpr), QIcon::Active, QIcon::On);
            result.addPixmap(pixmap(glyph, theme::textFaint, size, dpr), QIcon::Disabled, QIcon::Off);
        }
    }
    return result;
}

QPixmap preview(Preview kind, quint64 seed, int size, qreal dpr) {
    QPixmap pm(QSize(size, size) * dpr);
    pm.setDevicePixelRatio(dpr);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF r(0, 0, size, size);
    // Studio backdrop shared by all previews so a grid of tiles reads as one set.
    QLinearGradient backdrop(r.topLeft(), r.bottomLeft());
    backdrop.setColorAt(0, QColor(0x34363d));
    backdrop.setColorAt(1, QColor(0x1a1b1f));
    p.setPen(Qt::NoPen);
    p.setBrush(backdrop);
    p.drawRoundedRect(r, 5, 5);
    const QRectF inner = r.adjusted(size * 0.16, size * 0.16, -size * 0.16, -size * 0.16);
    const int hue = static_cast<int>((seed * 2654435761u) % 360u);

    switch (kind) {
    case Preview::Material: {
        // Shaded studio sphere with a soft contact shadow and key highlight.
        QRadialGradient shadow(QPointF(r.center().x(), inner.bottom() + size * 0.03), size * 0.34);
        shadow.setColorAt(0, QColor(0, 0, 0, 140));
        shadow.setColorAt(1, QColor(0, 0, 0, 0));
        p.setBrush(shadow);
        p.drawEllipse(QPointF(r.center().x(), inner.bottom() + size * 0.03), size * 0.34, size * 0.07);
        const QColor albedo = QColor::fromHsv(hue, 120, 210);
        QRadialGradient body(inner.topLeft() + QPointF(inner.width() * 0.35, inner.height() * 0.3), inner.width() * 0.85);
        body.setColorAt(0, albedo.lighter(150));
        body.setColorAt(0.45, albedo);
        body.setColorAt(1, albedo.darker(420));
        p.setBrush(body);
        p.drawEllipse(inner);
        QRadialGradient spec(inner.topLeft() + QPointF(inner.width() * 0.32, inner.height() * 0.26), inner.width() * 0.16);
        spec.setColorAt(0, QColor(255, 255, 255, 220));
        spec.setColorAt(1, QColor(255, 255, 255, 0));
        p.setBrush(spec);
        p.drawEllipse(inner);
        QPen rim(QColor(255, 255, 255, 40), 1.0);
        p.setPen(rim);
        p.setBrush(Qt::NoBrush);
        p.drawArc(inner.adjusted(1, 1, -1, -1), 200 * 16, 140 * 16);
        break;
    }
    case Preview::Texture: {
        const int cells = 6;
        const qreal cell = inner.width() / cells;
        p.save();
        QPainterPath clip; clip.addRoundedRect(inner, 3, 3);
        p.setClipPath(clip);
        for (int y = 0; y < cells; ++y)
            for (int x = 0; x < cells; ++x) {
                p.setBrush(((x + y) & 1) ? QColor(0xe9ebef) : QColor(0xb9bdc6));
                p.drawRect(QRectF(inner.left() + x * cell, inner.top() + y * cell, cell + 0.5, cell + 0.5));
            }
        p.restore();
        p.setPen(QPen(QColor(255, 255, 255, 50), 1));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(inner, 3, 3);
        break;
    }
    case Preview::Mesh: {
        // Wireframe triangle on a perspective ground grid.
        p.setPen(QPen(QColor(255, 255, 255, 22), 1));
        for (int i = 0; i <= 6; ++i) {
            const qreal t = i / 6.0;
            p.drawLine(QPointF(r.left() + r.width() * t, r.bottom()), QPointF(r.center().x() + (t - 0.5) * size * 0.4, r.height() * 0.62));
        }
        for (qreal y : {0.68, 0.76, 0.87}) p.drawLine(QPointF(0, r.height() * y), QPointF(r.width(), r.height() * y));
        const QPolygonF tri{{r.center().x(), inner.top()}, {inner.right(), inner.bottom() - size * 0.06}, {inner.left(), inner.bottom() - size * 0.06}};
        QLinearGradient fill(tri[0], tri[2]);
        fill.setColorAt(0, QColor(theme::mesh.red(), theme::mesh.green(), theme::mesh.blue(), 90));
        fill.setColorAt(1, QColor(theme::mesh.red(), theme::mesh.green(), theme::mesh.blue(), 25));
        p.setBrush(fill);
        p.setPen(QPen(theme::mesh, 1.4));
        p.drawPolygon(tri);
        p.setBrush(theme::mesh);
        for (const auto& v : tri) p.drawEllipse(v, 2.2, 2.2);
        break;
    }
    case Preview::Shader: {
        QPainterPath clip; clip.addRoundedRect(inner, 4, 4);
        QLinearGradient code(inner.topLeft(), inner.bottomRight());
        code.setColorAt(0, QColor(0x1b2433));
        code.setColorAt(1, QColor(0x281a2c));
        p.setBrush(code);
        p.drawPath(clip);
        const qreal line = inner.height() / 7.0;
        const QColor tokens[] = {theme::shader, theme::accentHi, theme::textDim, theme::material};
        for (int i = 0; i < 5; ++i) {
            const qreal y = inner.top() + line * (i + 1);
            const qreal indent = (i == 1 || i == 2 || i == 3) ? inner.width() * 0.12 : 0;
            const qreal w = inner.width() * (0.3 + 0.1 * ((seed >> (i * 3)) % 5));
            p.setBrush(tokens[i % 4]);
            p.drawRoundedRect(QRectF(inner.left() + inner.width() * 0.1 + indent, y, std::min(w, inner.width() * 0.75 - indent), line * 0.42), 1.5, 1.5);
        }
        break;
    }
    }
    return pm;
}
} // namespace lab
