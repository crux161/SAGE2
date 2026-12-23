// SPDX-License-Identifier: MPL-2.0
#include "icons.hpp"
#include "theme.hpp"
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QRadialGradient>
#include <algorithm>
#include <array>
#include <cmath>
#include <initializer_list>
#include <utility>

namespace lab {
namespace {
// Every glyph is drawn into a 16x16 design grid with a 1.4px stroke.
void arrowHead(QPainter& p, QPointF tip, qreal angleDeg, qreal len = 3.2) {
    const qreal a = qDegreesToRadians(angleDeg);
    const QPointF l = tip - QPointF(std::cos(a - 0.6) * len, std::sin(a - 0.6) * len);
    const QPointF r = tip - QPointF(std::cos(a + 0.6) * len, std::sin(a + 0.6) * len);
    p.drawPolyline(QPolygonF{l, tip, r});
}

void draw(QPainter& p, Glyph g, const QColor& c) {
    QPen pen(c, 1.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    p.setPen(pen);
    p.setBrush(Qt::NoBrush);
    switch (g) {
    case Glyph::Scene:
        p.drawEllipse(QRectF(2, 2, 12, 12));
        p.drawEllipse(QRectF(5.2, 2, 5.6, 12));
        p.drawLine(QPointF(2.4, 8), QPointF(13.6, 8));
        break;
    case Glyph::Entity: {
        const QPolygonF hex{{8, 1.8}, {13.6, 4.9}, {13.6, 11.1}, {8, 14.2}, {2.4, 11.1}, {2.4, 4.9}};
        p.drawPolygon(hex);
        p.drawPolyline(QPolygonF{{2.6, 5}, {8, 8}, {13.4, 5}});
        p.drawLine(QPointF(8, 8), QPointF(8, 14));
        break;
    }
    case Glyph::Mesh:
        p.drawPolygon(QPolygonF{{8, 2.4}, {13.8, 13}, {2.2, 13}});
        p.drawLine(QPointF(8, 2.4), QPointF(8, 13));
        p.setBrush(c);
        for (QPointF v : {QPointF(8, 2.4), QPointF(13.8, 13), QPointF(2.2, 13)}) p.drawEllipse(v, 1.3, 1.3);
        break;
    case Glyph::Material: {
        QRadialGradient grad(QPointF(6, 6), 8);
        grad.setColorAt(0, c.lighter(160));
        grad.setColorAt(1, c.darker(170));
        p.setBrush(grad);
        p.drawEllipse(QRectF(2, 2, 12, 12));
        break;
    }
    case Glyph::Texture:
        p.drawRoundedRect(QRectF(2, 2, 12, 12), 2, 2);
        p.setPen(Qt::NoPen);
        p.setBrush(c);
        p.drawRect(QRectF(2.5, 2.5, 5.5, 5.5));
        p.drawRect(QRectF(8, 8, 5.5, 5.5));
        break;
    case Glyph::Shader:
        p.drawPolyline(QPolygonF{{5.2, 4}, {1.8, 8}, {5.2, 12}});
        p.drawPolyline(QPolygonF{{10.8, 4}, {14.2, 8}, {10.8, 12}});
        p.drawLine(QPointF(9.2, 3), QPointF(6.8, 13));
        break;
    case Glyph::Search:
        p.drawEllipse(QRectF(2.2, 2.2, 8.4, 8.4));
        p.drawLine(QPointF(9.4, 9.4), QPointF(13.6, 13.6));
        break;
    case Glyph::Plus:
        p.drawLine(QPointF(8, 3), QPointF(8, 13));
        p.drawLine(QPointF(3, 8), QPointF(13, 8));
        break;
    case Glyph::Duplicate:
    case Glyph::Copy:
        p.drawRoundedRect(QRectF(5.5, 5.5, 8.5, 8.5), 1.6, 1.6);
        p.drawPolyline(QPolygonF{{3.5, 10.5}, {2, 10.5}, {2, 2}, {10.5, 2}, {10.5, 3.5}});
        break;
    case Glyph::Trash:
        p.drawLine(QPointF(2.5, 4), QPointF(13.5, 4));
        p.drawPolyline(QPolygonF{{6, 4}, {6, 2.2}, {10, 2.2}, {10, 4}});
        p.drawPolyline(QPolygonF{{4, 4}, {4.8, 14}, {11.2, 14}, {12, 4}});
        p.drawLine(QPointF(6.8, 6.8), QPointF(6.8, 11.4));
        p.drawLine(QPointF(9.2, 6.8), QPointF(9.2, 11.4));
        break;
    case Glyph::Refresh:
        p.drawArc(QRectF(2.5, 2.5, 11, 11), 60 * 16, 290 * 16);
        arrowHead(p, QPointF(11.6, 3.4), -20);
        break;
    case Glyph::Reset:
    case Glyph::Undo:
        p.drawArc(QRectF(3, 4, 10, 9), 90 * 16, -230 * 16);
        p.drawPolyline(QPolygonF{{2.4, 2.6}, {2.4, 6.8}, {6.6, 6.8}});
        break;
    case Glyph::Redo:
        p.drawArc(QRectF(3, 4, 10, 9), 90 * 16, 230 * 16);
        p.drawPolyline(QPolygonF{{13.6, 2.6}, {13.6, 6.8}, {9.4, 6.8}});
        break;
    case Glyph::Capture:
        p.drawRoundedRect(QRectF(1.8, 4.2, 12.4, 9.2), 2, 2);
        p.drawPolyline(QPolygonF{{5.2, 4.2}, {6.4, 2.4}, {9.6, 2.4}, {10.8, 4.2}});
        p.drawEllipse(QPointF(8, 8.8), 2.6, 2.6);
        break;
    case Glyph::Select: {
        p.setBrush(c);
        p.drawPolygon(QPolygonF{{3.5, 2}, {12, 9.2}, {8.2, 9.6}, {10.4, 14}, {8.6, 14.6}, {6.6, 10.4}, {3.5, 13}});
        break;
    }
    case Glyph::Move:
        p.drawLine(QPointF(8, 1.8), QPointF(8, 14.2));
        p.drawLine(QPointF(1.8, 8), QPointF(14.2, 8));
        arrowHead(p, QPointF(8, 1.8), -90, 2.8);
        arrowHead(p, QPointF(8, 14.2), 90, 2.8);
        arrowHead(p, QPointF(1.8, 8), 180, 2.8);
        arrowHead(p, QPointF(14.2, 8), 0, 2.8);
        break;
    case Glyph::Rotate:
        p.drawArc(QRectF(2.2, 2.2, 11.6, 11.6), 100 * 16, 300 * 16);
        arrowHead(p, QPointF(6.6, 2.4), 200, 3);
        p.setBrush(c);
        p.drawEllipse(QPointF(8, 8), 1.2, 1.2);
        break;
    case Glyph::Scale:
        p.drawRect(QRectF(2, 7, 7, 7));
        p.drawLine(QPointF(7, 9), QPointF(14, 2));
        p.drawPolyline(QPolygonF{{9.6, 2}, {14, 2}, {14, 6.4}});
        break;
    case Glyph::Brush:
        p.drawLine(QPointF(14, 2), QPointF(7.6, 8.4));
        p.setBrush(c);
        p.drawPath([] { QPainterPath path; path.moveTo(7.8, 7.4); path.cubicTo(4, 7.2, 4.6, 11.8, 2, 14); path.cubicTo(6.4, 14, 9.6, 12.4, 8.8, 8.4); path.closeSubpath(); return path; }());
        break;
    case Glyph::Grid:
        for (qreal x : {2.0, 9.0}) for (qreal y : {2.0, 9.0}) p.drawRoundedRect(QRectF(x, y, 5, 5), 1, 1);
        break;
    case Glyph::List:
        for (qreal y : {3.5, 8.0, 12.5}) { p.drawPoint(QPointF(2.6, y)); p.drawLine(QPointF(5.6, y), QPointF(13.6, y)); }
        break;
    case Glyph::Clear:
        p.drawEllipse(QRectF(2.2, 2.2, 11.6, 11.6));
        p.drawLine(QPointF(4, 12), QPointF(12, 4));
        break;
    case Glyph::Info:
        p.drawEllipse(QRectF(1.8, 1.8, 12.4, 12.4));
        p.drawLine(QPointF(8, 7.2), QPointF(8, 11.4));
        p.drawPoint(QPointF(8, 4.8));
        break;
    case Glyph::Warning:
        p.drawPolygon(QPolygonF{{8, 1.8}, {14.6, 13.6}, {1.4, 13.6}});
        p.drawLine(QPointF(8, 6), QPointF(8, 9.6));
        p.drawPoint(QPointF(8, 11.8));
        break;
    case Glyph::Error:
        p.drawEllipse(QRectF(1.8, 1.8, 12.4, 12.4));
        p.drawLine(QPointF(5.6, 5.6), QPointF(10.4, 10.4));
        p.drawLine(QPointF(10.4, 5.6), QPointF(5.6, 10.4));
        break;
    case Glyph::Layout:
        p.drawRoundedRect(QRectF(1.8, 2.4, 12.4, 11.2), 1.6, 1.6);
        p.drawLine(QPointF(5.6, 2.4), QPointF(5.6, 13.6));
        p.drawLine(QPointF(5.6, 10), QPointF(14.2, 10));
        break;
    case Glyph::LookDev: {
        p.drawEllipse(QRectF(2, 2, 12, 12));
        QPainterPath shade;
        shade.moveTo(8, 2);
        shade.arcTo(QRectF(2, 2, 12, 12), 90, -180);
        shade.arcTo(QRectF(5, 2, 6, 12), -90, 180);
        p.setBrush(c);
        p.drawPath(shade);
        break;
    }
    case Glyph::Sculpt: {
        QPainterPath blob;
        blob.moveTo(2, 12.6);
        blob.cubicTo(1.6, 6.6, 6.4, 3, 9.2, 5.2);
        blob.cubicTo(12, 7.4, 14.6, 8, 14, 12.6);
        blob.closeSubpath();
        p.drawPath(blob);
        p.drawLine(QPointF(10.6, 1.6), QPointF(7.6, 7.4));
        break;
    }
    case Glyph::Gpu:
        p.drawRoundedRect(QRectF(3.5, 3.5, 9, 9), 1.5, 1.5);
        p.drawRect(QRectF(6.2, 6.2, 3.6, 3.6));
        for (qreal t : {6.0, 10.0}) {
            p.drawLine(QPointF(t, 1.4), QPointF(t, 3.5)); p.drawLine(QPointF(t, 12.5), QPointF(t, 14.6));
            p.drawLine(QPointF(1.4, t), QPointF(3.5, t)); p.drawLine(QPointF(12.5, t), QPointF(14.6, t));
        }
        break;
    case Glyph::Float:
        p.drawRoundedRect(QRectF(2, 5, 9, 9), 1.4, 1.4);
        p.drawPolyline(QPolygonF{{5, 2}, {14, 2}, {14, 11}});
        break;
    case Glyph::Close:
        p.drawLine(QPointF(4, 4), QPointF(12, 12));
        p.drawLine(QPointF(12, 4), QPointF(4, 12));
        break;
    case Glyph::Check:
        p.drawPolyline(QPolygonF{{3, 8.4}, {6.6, 12}, {13, 4.4}});
        break;
    case Glyph::Symmetry:
        p.setPen(QPen(c, 1.2, Qt::DashLine, Qt::RoundCap));
        p.drawLine(QPointF(8, 1.5), QPointF(8, 14.5));
        p.setPen(pen);
        p.drawPolygon(QPolygonF{{6, 4}, {6, 12}, {1.8, 12}});
        p.drawPolygon(QPolygonF{{10, 4}, {10, 12}, {14.2, 12}});
        break;
    case Glyph::Stats:
        p.drawLine(QPointF(2, 14), QPointF(14, 14));
        for (auto [x, h] : std::initializer_list<std::pair<qreal, qreal>>{{4.0, 5.0}, {8.0, 9.0}, {12.0, 7.0}}) p.drawLine(QPointF(x, 12), QPointF(x, 12 - h));
        break;
    case Glyph::Frame:
        for (auto [x, y, dx, dy] : std::initializer_list<std::array<qreal, 4>>{{2, 2, 1, 1}, {14, 2, -1, 1}, {2, 14, 1, -1}, {14, 14, -1, -1}})
            p.drawPolyline(QPolygonF{{x, y + 4 * dy}, {x, y}, {x + 4 * dx, y}});
        p.drawEllipse(QPointF(8, 8), 2, 2);
        break;
    case Glyph::Folder:
        p.drawPolygon(QPolygonF{{1.8, 3}, {6.2, 3}, {7.8, 4.8}, {14.2, 4.8}, {14.2, 13}, {1.8, 13}});
        break;
    case Glyph::Link:
        p.drawRoundedRect(QRectF(1.6, 5.6, 7.2, 4.8), 2.4, 2.4);
        p.drawRoundedRect(QRectF(7.2, 5.6, 7.2, 4.8), 2.4, 2.4);
        break;
    case Glyph::More:
        p.setBrush(c);
        for (qreal x : {3.5, 8.0, 12.5}) p.drawEllipse(QPointF(x, 8), 1.1, 1.1);
        break;
    case Glyph::World: // partition tiles, finer towards one corner
        p.drawRoundedRect(QRectF(2, 2, 12, 12), 1.6, 1.6);
        p.drawLine(QPointF(8, 2), QPointF(8, 14));
        p.drawLine(QPointF(2, 8), QPointF(14, 8));
        p.drawLine(QPointF(11, 2), QPointF(11, 8));
        p.drawLine(QPointF(8, 5), QPointF(14, 5));
        break;
    case Glyph::Raise:
        p.drawPolyline(QPolygonF{{1.8, 13.4}, {5, 13.4}, {8, 9}, {11, 13.4}, {14.2, 13.4}});
        p.drawLine(QPointF(8, 6.6), QPointF(8, 1.8));
        arrowHead(p, QPointF(8, 1.8), -90, 3);
        break;
    case Glyph::Flatten:
        p.drawLine(QPointF(1.8, 13), QPointF(14.2, 13));
        p.drawLine(QPointF(8, 2), QPointF(8, 9.6));
        arrowHead(p, QPointF(8, 9.6), 90, 3);
        break;
    case Glyph::AddFoliage:
    case Glyph::ClearFoliage:
        p.drawPolygon(QPolygonF{{6, 1.8}, {10.4, 10.6}, {1.6, 10.6}});
        p.drawLine(QPointF(6, 10.6), QPointF(6, 14.2));
        p.drawLine(QPointF(10.4, 12.4), QPointF(14.6, 12.4));
        if (g == Glyph::AddFoliage) p.drawLine(QPointF(12.5, 10.3), QPointF(12.5, 14.5));
        break;
    case Glyph::PaintBiome: {
        QPainterPath drop;
        drop.moveTo(8, 1.8);
        drop.cubicTo(10.4, 5.2, 12.6, 7.6, 12.6, 10);
        drop.cubicTo(12.6, 15.6, 3.4, 15.6, 3.4, 10);
        drop.cubicTo(3.4, 7.6, 5.6, 5.2, 8, 1.8);
        p.drawPath(drop);
        p.setClipPath(drop);
        p.fillRect(QRectF(2, 10, 12, 6), c);
        p.setClipping(false);
        break;
    }
    case Glyph::Focus:
        p.drawEllipse(QPointF(8, 8), 4.2, 4.2);
        for (auto [x, y] : std::initializer_list<std::pair<qreal, qreal>>{{0, -1}, {1, 0}, {0, 1}, {-1, 0}})
            p.drawLine(QPointF(8 + x * 4.2, 8 + y * 4.2), QPointF(8 + x * 6.8, 8 + y * 6.8));
        p.setBrush(c);
        p.drawEllipse(QPointF(8, 8), 0.8, 0.8);
        break;
    }
}
} // namespace

QPixmap pixmap(Glyph glyph, const QColor& color, int size, qreal dpr) {
    QPixmap pm(QSize(size, size) * dpr);
    pm.setDevicePixelRatio(dpr);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    p.scale(size / 16.0, size / 16.0);
    draw(p, glyph, color);
    return pm;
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
