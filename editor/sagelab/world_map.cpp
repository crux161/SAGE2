// SPDX-License-Identifier: MPL-2.0
#include "world_panel.hpp"
#include <QContextMenuEvent>
#include <QElapsedTimer>
#include <QLocale>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

namespace lab {
namespace {
constexpr double kBackdropTexel = 64.0; // metres
constexpr int kBackdropCoarsest = 8;
// One-hue ramp, finest level brightest; the other two marks were checked
// against it for colour-vision deficiency on the map surface.
const std::array<QColor, 5> kLevels{QColor(0x9cc8ff), QColor(0x6ea9f2), QColor(0x4a86d0), QColor(0x38669f), QColor(0x2f4f78)};
const QColor kVolume{0xd96a98};
const QColor kLoading{0xc4942e};
const char* const kBiomeNames[] = {"Coast", "Forest", "Mountain", "City", "Islands"};

QColor alpha(QColor c, int a) { c.setAlpha(a); return c; }
const QColor& levelColor(std::uint32_t level) { return kLevels[std::min<std::size_t>(level, kLevels.size() - 1)]; }

QFont small(const QWidget* w, int px = 11, bool bold = false) {
    QFont f = w->font();
    f.setPixelSize(px);
    if (bold) f.setWeight(QFont::DemiBold);
    return f;
}

void drawCamera(QPainter& p, QPointF at, float yawDeg, qreal size) {
    p.save();
    p.translate(at);
    p.rotate(static_cast<qreal>(yawDeg)); // yaw 0 looks along -z, which is up on the map
    const QPolygonF arrow{{0, -size}, {size * 0.72, size * 0.8}, {0, size * 0.38}, {-size * 0.72, size * 0.8}};
    p.setPen(QPen(QColor(0x111214), 1.6));
    p.setBrush(Qt::white);
    p.drawPolygon(arrow);
    p.restore();
}
void drawFocus(QPainter& p, QPointF at) {
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(QColor(0x111214), 4));
    p.drawEllipse(at, 5.5, 5.5);
    p.setPen(QPen(Qt::white, 1.8));
    p.drawEllipse(at, 5.5, 5.5);
    p.setPen(Qt::NoPen);
    p.setBrush(Qt::white);
    p.drawEllipse(at, 1.7, 1.7);
}
void drawOverride(QPainter& p, QPointF at, qreal radius) {
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(QColor(0x111214), 3));
    p.drawEllipse(at, radius, radius);
    p.setPen(QPen(theme::text, 1.3));
    p.drawEllipse(at, radius, radius);
}
} // namespace

QString grouped(double value, int decimals) {
    QLocale c = QLocale::c();
    c.setNumberOptions(QLocale::DefaultNumberOptions);
    return c.toString(value, 'f', decimals).replace(',', QChar(0x2009)).replace('-', QChar(0x2212));
}

QString worldOverrideTitle(const Sage2WorldOverride& o) {
    switch (o.kind) {
    case SAGE2_WORLD_OVERRIDE_RAISE:
        return QString(o.strength < 0 ? "Lower %1 m" : "Raise %1 m").arg(std::abs(static_cast<double>(o.strength)), 0, 'f', 1);
    case SAGE2_WORLD_OVERRIDE_FLATTEN: return QString("Flatten to %1 m").arg(static_cast<double>(o.strength), 0, 'f', 1);
    case SAGE2_WORLD_OVERRIDE_CLEAR_FOLIAGE: return QString("Clear %1%").arg(std::lround(o.strength * 100));
    case SAGE2_WORLD_OVERRIDE_ADD_FOLIAGE: return QString("Plant %1%").arg(std::lround(o.strength * 100));
    default: return QString("Paint %1 %2%").arg(kBiomeNames[std::min(o.biome, SAGE2_BIOME_COUNT - 1u)]).arg(std::lround(o.strength * 100));
    }
}

// ----------------------------------------------------------------- WorldMap
WorldMap::WorldMap(QWidget* parent) : QWidget(parent) {
    setMouseTracking(true);
    setMinimumSize(200, 96);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    setCursor(Qt::CrossCursor);
    setAccessibleName("World partition map");
}

void WorldMap::begin(std::vector<Sage2WorldNodeInfo> nodes, QPolygonF route) {
    open_ = true;
    double x0 = std::numeric_limits<double>::max(), z0 = x0, x1 = -x0, z1 = -x0;
    for (const auto& n : nodes) {
        x0 = std::min(x0, n.bounds_min.x); x1 = std::max(x1, n.bounds_max.x);
        z0 = std::min(z0, n.bounds_min.z); z1 = std::max(z1, n.bounds_max.z);
    }
    if (x1 > x0 && z1 > z0) extent_ = QRectF(QPointF(x0, z0), QPointF(x1, z1));
    route_ = std::move(route);
    const int w = std::max(1, static_cast<int>(std::ceil(extent_.width() / kBackdropTexel)));
    const int h = std::max(1, static_cast<int>(std::ceil(extent_.height() / kBackdropTexel)));
    backdrop_ = QImage(w, h, QImage::Format_RGB32);
    backdrop_.fill(QColor(0x1b1d21));
    heights_.assign(static_cast<std::size_t>(w) * static_cast<std::size_t>(h), 0.0f);
    backdropStep_ = kBackdropCoarsest;
    backdropCursor_ = 0;
    nodes_.clear();
    setNodes(std::move(nodes));
    fit();
}

void WorldMap::reset() {
    open_ = false;
    nodes_.clear();
    foci_.clear();
    route_.clear();
    brushTarget_.reset();
    backdrop_ = {};
    backdropStep_ = 0;
    layerDirty_ = true;
    if (readout) readout({});
    update();
}

void WorldMap::setNodes(std::vector<Sage2WorldNodeInfo> nodes) {
    if (nodes.size() == nodes_.size() && (nodes.empty() || !std::memcmp(nodes.data(), nodes_.data(), nodes.size() * sizeof(nodes[0])))) return;
    nodes_ = std::move(nodes);
    layerDirty_ = true;
    update();
}

void WorldMap::setCamera(const Sage2WorldPosition& eye, float yawDeg, float fovDeg) {
    if (eye.x == eye_.x && eye.z == eye_.z && yawDeg == yaw_ && fovDeg == fov_) return;
    eye_ = eye;
    yaw_ = yawDeg;
    fov_ = fovDeg;
    if (follow_ && !dragging_) {
        center_ = {eye.x, eye.z};
        clampView();
        layerDirty_ = true;
    }
    update();
}

void WorldMap::setFoci(std::vector<Sage2WorldPosition> foci) { foci_ = std::move(foci); update(); }
void WorldMap::setOverrides(std::vector<WorldOverrideView> overrides) { overrides_ = std::move(overrides); update(); }
void WorldMap::setBrush(std::optional<Sage2WorldPosition> target, double radius) {
    if (target.has_value() == brushTarget_.has_value() && radius == brushRadius_ &&
        (!target || (target->x == brushTarget_->x && target->z == brushTarget_->z))) return;
    brushTarget_ = target;
    brushRadius_ = radius;
    update();
}
void WorldMap::setClick(Click click) { click_ = click; update(); }

void WorldMap::fit() {
    fitted_ = true;
    center_ = extent_.center();
    scale_ = std::max(1e-4, std::min((width() - 12) / extent_.width(), (height() - 12) / extent_.height()));
    layerDirty_ = true;
    update();
}

void WorldMap::clampView() {
    center_.setX(std::clamp(center_.x(), extent_.left(), extent_.right()));
    center_.setY(std::clamp(center_.y(), extent_.top(), extent_.bottom()));
}

QPointF WorldMap::toWidget(double x, double z) const {
    return {width() * 0.5 + (x - center_.x()) * scale_, height() * 0.5 + (z - center_.y()) * scale_};
}
QPointF WorldMap::toWorld(QPointF p) const {
    return {center_.x() + (p.x() - width() * 0.5) / scale_, center_.y() + (p.y() - height() * 0.5) / scale_};
}

void WorldMap::refineBackdrop(double budgetMs) {
    if (!open_ || !backdropStep_ || !sample) return;
    QElapsedTimer clock;
    clock.start();
    const int w = backdrop_.width(), h = backdrop_.height();
    const int cols = (w + backdropStep_ - 1) / backdropStep_, rows = (h + backdropStep_ - 1) / backdropStep_;
    while (static_cast<double>(clock.nsecsElapsed()) * 1e-6 < budgetMs) {
        if (backdropCursor_ >= cols * rows) {
            backdropStep_ /= 2;
            backdropCursor_ = 0;
            if (!backdropStep_) shadeBackdrop();
            break;
        }
        const int step = backdropStep_, tx = backdropCursor_ % cols * step, tz = backdropCursor_ / cols * step;
        ++backdropCursor_;
        if (step < kBackdropCoarsest && tx % (step * 2) == 0 && tz % (step * 2) == 0) continue; // sampled by the coarser pass
        Sage2WorldSurfaceSample s{};
        if (!sample(extent_.left() + (tx + 0.5) * kBackdropTexel, extent_.top() + (tz + 0.5) * kBackdropTexel, s)) return;
        // Muted terrain tints: the node overlay must stay the loudest thing here.
        static constexpr float tint[SAGE2_BIOME_COUNT][3] = {{58, 56, 48}, {38, 54, 42}, {56, 58, 63}, {62, 52, 46}, {44, 56, 54}};
        float rgb[3]{};
        for (std::uint32_t b = 0; b < SAGE2_BIOME_COUNT; ++b)
            for (int c = 0; c < 3; ++c) rgb[c] += tint[b][c] * s.biome_weights[b];
        for (float& c : rgb) c += (98.0f - c) * std::clamp(s.snow, 0.0f, 1.0f) * 0.7f;
        if (s.height < 0.0) {
            const float deep = static_cast<float>(std::clamp(-s.height / 60.0, 0.0, 1.0));
            rgb[0] = 26.0f - 8.0f * deep; rgb[1] = 42.0f - 14.0f * deep; rgb[2] = 56.0f - 18.0f * deep;
        }
        const QRgb pixel = qRgb(static_cast<int>(rgb[0]), static_cast<int>(rgb[1]), static_cast<int>(rgb[2]));
        for (int z = tz; z < std::min(h, tz + step); ++z)
            for (int x = tx; x < std::min(w, tx + step); ++x) {
                backdrop_.setPixel(x, z, pixel);
                heights_[static_cast<std::size_t>(z * w + x)] = static_cast<float>(s.height);
            }
    }
    layerDirty_ = true;
    update();
}

void WorldMap::shadeBackdrop() {
    const int w = backdrop_.width(), h = backdrop_.height();
    auto at = [&](int x, int z) { return std::max(0.0f, heights_[static_cast<std::size_t>(std::clamp(z, 0, h - 1) * w + std::clamp(x, 0, w - 1))]); };
    for (int z = 0; z < h; ++z) {
        auto* line = reinterpret_cast<QRgb*>(backdrop_.scanLine(z));
        for (int x = 0; x < w; ++x) {
            const float relief = (at(x + 1, z) - at(x - 1, z) + at(x, z + 1) - at(x, z - 1)) / 128.0f; // lit from the north-west
            const float k = std::clamp(1.0f + relief * 0.9f, 0.55f, 1.6f);
            auto lit = [k](int c) { return std::min(255, static_cast<int>(static_cast<float>(c) * k)); };
            line[x] = qRgb(lit(qRed(line[x])), lit(qGreen(line[x])), lit(qBlue(line[x])));
        }
    }
}

void WorldMap::paintLayer() {
    const qreal dpr = devicePixelRatioF();
    layer_ = QPixmap(size() * dpr);
    layer_.setDevicePixelRatio(dpr);
    layer_.fill(QColor(0x141518));
    layerDirty_ = false;
    QPainter p(&layer_);
    const QRectF world(toWidget(extent_.left(), extent_.top()), toWidget(extent_.right(), extent_.bottom()));
    if (!backdrop_.isNull()) {
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        p.drawImage(world, backdrop_);
    }
    // One-kilometre grid, dropped when it would turn into noise.
    const double step = scale_ * 1000.0 >= 24.0 ? 1000.0 : 4000.0;
    p.setPen(QPen(QColor(255, 255, 255, 14), 1));
    for (double x = std::ceil(extent_.left() / step) * step; x <= extent_.right(); x += step) p.drawLine(toWidget(x, extent_.top()), toWidget(x, extent_.bottom()));
    for (double z = std::ceil(extent_.top() / step) * step; z <= extent_.bottom(); z += step) p.drawLine(toWidget(extent_.left(), z), toWidget(extent_.right(), z));

    p.setRenderHint(QPainter::Antialiasing);
    const QRectF view(rect());
    auto box = [&](const Sage2WorldNodeInfo& n) { return QRectF(toWidget(n.bounds_min.x, n.bounds_min.z), toWidget(n.bounds_max.x, n.bounds_max.z)); };
    // Coarse to fine, then volumes, then in-flight nodes, so small marks end on top.
    for (std::uint32_t level = kLevels.size(); level-- > 0;)
        for (const auto& n : nodes_) {
            if (n.kind != 0 || n.level != level || n.state < 2) continue;
            const QRectF r = box(n);
            if (!r.intersects(view)) continue;
            const QColor& c = levelColor(level);
            if (n.state == 3) {
                p.setPen(Qt::NoPen);
                p.setBrush(alpha(c, 118));
                const qreal gap = r.width() > 5 ? 0.5 : 0.0;
                p.drawRect(r.adjusted(gap, gap, -gap, -gap));
            } else if (r.width() > 3) {
                p.setBrush(Qt::NoBrush);
                p.setPen(QPen(alpha(c, 130), 1));
                p.drawRect(r.adjusted(1, 1, -1, -1));
            }
        }
    for (const auto& n : nodes_) {
        if (n.kind != 1) continue;
        const QRectF full = box(n);
        if (!full.intersects(view)) continue;
        const qreal inset = std::min(full.width() * 0.18, 4.0);
        const QRectF r = full.adjusted(inset, inset, -inset, -inset);
        p.setPen(n.state == 3 ? QPen(kVolume, 1) : QPen(alpha(kVolume, n.state == 2 ? 170 : 70), 1));
        p.setBrush(n.state == 3 ? QBrush(alpha(kVolume, 110)) : QBrush(Qt::NoBrush));
        p.drawRect(r);
    }
    p.setPen(QPen(kLoading, 1.4, Qt::DashLine));
    p.setBrush(alpha(kLoading, 40));
    for (const auto& n : nodes_)
        if (n.state == 1) if (const QRectF r = box(n); r.intersects(view)) p.drawRect(r.adjusted(1, 1, -1, -1));
    if (route_.size() > 1) {
        QPolygonF line;
        for (const auto& pt : route_) line << toWidget(pt.x(), pt.y());
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(QColor(255, 255, 255, 90), 1.2));
        p.drawPolyline(line);
    }
}

void WorldMap::paintEvent(QPaintEvent*) {
    QElapsedTimer clock;
    clock.start();
    QPainter p(this);
    if (!open_) {
        p.fillRect(rect(), QColor(0x18191c));
        p.setPen(theme::textDim);
        p.setFont(small(this, 13, true));
        p.drawText(rect().adjusted(12, 0, -12, -22), Qt::AlignCenter, "No world open");
        p.setPen(QColor(0x7c818c));
        p.setFont(small(this, 12));
        p.drawText(rect().adjusted(12, 22, -12, 0), Qt::AlignCenter, "Open or cook one in the World panel to see its partition.");
        return;
    }
    if (layerDirty_ || layer_.size() != size() * devicePixelRatioF()) paintLayer();
    p.drawPixmap(0, 0, layer_);
    p.setRenderHint(QPainter::Antialiasing);

    // Biome captions sit on the northern edge, one above each station.
    p.setFont(small(this, 11, true));
    const qreal top = std::max(4.0, toWidget(0, extent_.top()).y() + 4.0);
    for (const auto& s : worldStations) {
        const QPointF at = toWidget(s.x, s.z);
        const QRectF r(at.x() - 40, top, 80, 16);
        p.setPen(QColor(0, 0, 0, 170));
        p.drawText(r.translated(0, 1), Qt::AlignCenter, s.name);
        p.setPen(theme::text);
        p.drawText(r, Qt::AlignCenter, s.name);
    }
    for (const auto& o : overrides_) drawOverride(p, toWidget(o.desc.center.x, o.desc.center.z), std::max(3.5, static_cast<double>(o.desc.radius_m) * scale_));
    if (brushTarget_) {
        const QPointF at = toWidget(brushTarget_->x, brushTarget_->z);
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(theme::accentHi, 1.4, Qt::DashLine));
        const qreal r = std::max(5.0, brushRadius_ * scale_);
        p.drawEllipse(at, r, r);
    }
    if (hovering_ && click_ == Click::Brush && !dragging_) {
        p.setBrush(alpha(theme::accent, 40));
        p.setPen(QPen(theme::accentHi, 1.4));
        const qreal r = std::max(5.0, brushRadius_ * scale_);
        p.drawEllipse(hover_, r, r);
    }
    const QPointF eye = toWidget(eye_.x, eye_.z);
    QPainterPath cone;
    cone.moveTo(eye);
    cone.arcTo(QRectF(eye.x() - 46, eye.y() - 46, 92, 92), 90.0 - static_cast<double>(yaw_) + static_cast<double>(fov_) * 0.5, -static_cast<double>(fov_));
    cone.closeSubpath();
    QRadialGradient fade(eye, 46);
    fade.setColorAt(0, QColor(255, 255, 255, 120));
    fade.setColorAt(1, QColor(255, 255, 255, 0));
    p.setPen(Qt::NoPen);
    p.setBrush(fade);
    p.drawPath(cone);
    for (std::size_t i = 0; i < foci_.size(); ++i) {
        const QPointF at = toWidget(foci_[i].x, foci_[i].z);
        drawFocus(p, at);
        p.setPen(Qt::white);
        p.drawText(at + QPointF(10, 4), QString::number(i + 1));
    }
    drawCamera(p, eye, yaw_, 9);

    // Scale bar: the longest round length that stays under 110 px.
    double metres = 100;
    for (double m : {200.0, 500.0, 1000.0, 2000.0, 5000.0}) if (m * scale_ <= 110) metres = m;
    const qreal len = metres * scale_, y = height() - 10.0, x = width() - 12.0 - len;
    p.setPen(QPen(theme::text, 1.4));
    p.drawPolyline(QPolygonF{{x, y - 4}, {x, y}, {x + len, y}, {x + len, y - 4}});
    p.setFont(small(this, 10));
    p.drawText(QRectF(x - 40, y - 18, len + 80, 13), Qt::AlignCenter, metres >= 1000 ? QString("%1 km").arg(metres / 1000) : QString("%1 m").arg(metres));
    paintMs_ = std::max(paintMs_ * 0.95, static_cast<double>(clock.nsecsElapsed()) * 1e-6);
}

void WorldMap::resizeEvent(QResizeEvent*) {
    if (fitted_) fit();
    layerDirty_ = true;
}

void WorldMap::mousePressEvent(QMouseEvent* e) {
    if (!open_ || (e->button() != Qt::LeftButton && e->button() != Qt::MiddleButton)) return;
    dragging_ = true;
    moved_ = e->button() == Qt::MiddleButton;
    press_ = last_ = e->position();
}

void WorldMap::mouseMoveEvent(QMouseEvent* e) {
    if (!open_) return;
    hover_ = e->position();
    hovering_ = true;
    if (dragging_) {
        if (!moved_ && (hover_ - press_).manhattanLength() < 5) return; // still a click
        moved_ = true;
        setCursor(Qt::ClosedHandCursor);
        center_ -= (hover_ - last_) / scale_;
        clampView();
        last_ = hover_;
        fitted_ = false;
        layerDirty_ = true;
        update();
        return;
    }
    report(hover_);
    if (click_ == Click::Brush) update();
}

void WorldMap::mouseReleaseEvent(QMouseEvent* e) {
    if (!dragging_) return;
    dragging_ = false;
    setCursor(Qt::CrossCursor);
    if (moved_ || e->button() != Qt::LeftButton) return;
    const QPointF at = toWorld(e->position());
    if (!extent_.contains(at)) return;
    if (click_ == Click::Teleport && teleport) teleport(at.x(), at.y());
    else if (click_ == Click::Brush && brush) brush(at.x(), at.y());
    else if (click_ == Click::Focus && addFocus) addFocus(at.x(), at.y());
}

void WorldMap::wheelEvent(QWheelEvent* e) {
    if (!open_) return;
    const QPointF anchor = toWorld(e->position());
    const double fitScale = std::min((width() - 12) / extent_.width(), (height() - 12) / extent_.height());
    scale_ = std::clamp(scale_ * std::pow(1.0016, e->angleDelta().y()), fitScale, 4.0);
    center_ = anchor - (e->position() - QPointF(width() * 0.5, height() * 0.5)) / scale_;
    clampView();
    fitted_ = false;
    if (scale_ <= fitScale) fit();
    layerDirty_ = true;
    update();
    e->accept();
}

void WorldMap::contextMenuEvent(QContextMenuEvent* e) {
    const QPointF at = toWorld(QPointF(e->pos()));
    if (!open_ || !extent_.contains(at)) return;
    QMenu menu(this);
    menu.addAction(icon(Glyph::Entity), "Teleport camera here", this, [this, at] { if (teleport) teleport(at.x(), at.y()); });
    menu.addAction(icon(Glyph::Brush), "Apply brush here", this, [this, at] { if (brush) brush(at.x(), at.y()); });
    auto* add = menu.addAction(icon(Glyph::Focus), "Add streaming focus here", this, [this, at] { if (addFocus) addFocus(at.x(), at.y()); });
    add->setEnabled(foci_.size() < SAGE2_WORLD_MAX_FOCI);
    if (!foci_.empty()) {
        menu.addSeparator();
        for (std::size_t i = 0; i < foci_.size(); ++i)
            menu.addAction(icon(Glyph::Trash), QString("Remove focus %1").arg(i + 1), this, [this, i] { if (removeFocus) removeFocus(static_cast<int>(i)); });
    }
    menu.exec(e->globalPos());
}

void WorldMap::leaveEvent(QEvent*) {
    hovering_ = false;
    if (readout) readout({});
    update();
}

void WorldMap::report(QPointF p) {
    if (!readout) return;
    const QPointF at = toWorld(p);
    Sage2WorldSurfaceSample s{};
    if (!extent_.contains(at) || !sample || !sample(at.x(), at.y(), s)) { readout({}); return; }
    QString text = QString("x %1  z %2  ·  %3 m  ·  %4").arg(grouped(at.x()), grouped(at.y()), grouped(s.height), kBiomeNames[s.dominant_biome % SAGE2_BIOME_COUNT]);
    const Sage2WorldNodeInfo* best = nullptr; // the finest streamed node under the cursor
    for (const auto& n : nodes_) {
        if (n.state == 0 || at.x() < n.bounds_min.x || at.x() > n.bounds_max.x || at.y() < n.bounds_min.z || at.y() > n.bounds_max.z) continue;
        if (!best || n.kind > best->kind || (n.kind == best->kind && n.level < best->level)) best = &n;
    }
    static constexpr const char* states[] = {"unloaded", "loading", "resident", "drawn"};
    if (best) text += QString("  ·  %1 %2, %3 pages").arg(best->kind ? QString("Volume") : QString("LOD %1").arg(best->level), states[best->state & 3u]).arg(best->pages);
    readout(text);
}

// -------------------------------------------------------------- WorldLegend
WorldLegend::WorldLegend(QWidget* parent) : QWidget(parent) {
    QSizePolicy policy(QSizePolicy::Preferred, QSizePolicy::Minimum);
    policy.setHeightForWidth(true);
    setSizePolicy(policy);
}

int WorldLegend::arrange(int width, QPainter* p) const {
    const QFont font = small(this);
    const QFontMetrics fm(font);
    constexpr int line = 19;
    int x = 0, y = 0;
    auto item = [&](int swatch, const QString& text, auto&& draw) {
        const int gap = swatch ? 6 : 0;
        const int w = swatch + gap + fm.horizontalAdvance(text) + 14;
        if (x > 0 && x + w - 14 > width) { x = 0; y += line; }
        if (p) {
            draw(QRectF(x, y + 3, swatch, 11));
            p->setFont(font);
            p->setPen(theme::textDim);
            p->drawText(QRect(x + swatch + gap, y, w, line - 1), Qt::AlignVCenter | Qt::AlignLeft, text);
        }
        x += w;
    };
    item(0, "Drawn terrain tiles", [](QRectF) {});
    item(5 * 12, "128 m to 2 km", [&](QRectF r) {
        p->setPen(Qt::NoPen);
        for (std::size_t i = 0; i < kLevels.size(); ++i) { p->setBrush(kLevels[i]); p->drawRect(QRectF(r.left() + static_cast<qreal>(i) * 12, r.top(), 10, r.height())); }
    });
    item(12, "Resident, not drawn", [&](QRectF r) { p->setBrush(Qt::NoBrush); p->setPen(QPen(kLevels[1], 1)); p->drawRect(r.adjusted(.5, .5, -.5, -.5)); });
    item(12, "Loading", [&](QRectF r) { p->setBrush(alpha(kLoading, 60)); p->setPen(QPen(kLoading, 1.2, Qt::DashLine)); p->drawRect(r.adjusted(.5, .5, -.5, -.5)); });
    item(12, "3D volume cell", [&](QRectF r) { p->setBrush(alpha(kVolume, 130)); p->setPen(QPen(kVolume, 1)); p->drawRect(r.adjusted(.5, .5, -.5, -.5)); });
    item(12, "Camera", [&](QRectF r) { drawCamera(*p, r.center(), 0, 6); });
    item(14, "Extra focus", [&](QRectF r) { drawFocus(*p, r.center()); });
    item(12, "Override", [&](QRectF r) { drawOverride(*p, r.center(), 5); });
    item(12, "Brush target", [&](QRectF r) { p->setBrush(Qt::NoBrush); p->setPen(QPen(theme::accentHi, 1.4, Qt::DashLine)); p->drawEllipse(r.center(), 5, 5); });
    return y + line;
}

void WorldLegend::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    arrange(width(), &p);
}

// --------------------------------------------------------------- BudgetBars
BudgetBars::BudgetBars(QWidget* parent) : QWidget(parent) { setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed); }

void BudgetBars::set(float p50, float p95, float p99, double budget) {
    ms_ = {p50, p95, p99};
    budget_ = budget;
    setToolTip(QString("Main-thread streaming cost per frame\np50 %1 ms · p95 %2 ms · p99 %3 ms\nBudget %4 ms")
        .arg(static_cast<double>(p50), 0, 'f', 3).arg(static_cast<double>(p95), 0, 'f', 3).arg(static_cast<double>(p99), 0, 'f', 3).arg(budget, 0, 'f', 1));
    update();
}

void BudgetBars::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setFont(small(this));
    const qreal left = 30, right = width() - 58.0, top = 16;
    const double span = std::max(budget_ * 1.5, static_cast<double>(ms_[2]) * 1.08);
    const qreal mark = left + (right - left) * budget_ / span;
    static constexpr const char* names[] = {"p50", "p95", "p99"};
    for (int i = 0; i < 3; ++i) {
        const qreal y = top + i * 18.0;
        const double v = static_cast<double>(ms_[static_cast<std::size_t>(i)]);
        const bool over = v > budget_;
        p.setPen(theme::textDim);
        p.drawText(QRectF(0, y, left, 16), Qt::AlignVCenter | Qt::AlignLeft, names[i]);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0x141518));
        p.drawRoundedRect(QRectF(left, y + 4, right - left, 8), 2, 2);
        p.setBrush(over ? kLoading : theme::accent);
        p.drawRoundedRect(QRectF(left, y + 4, std::max(2.0, (right - left) * v / span), 8), 2, 2);
        p.setPen(theme::text);
        p.drawText(QRectF(right, y, width() - right, 16), Qt::AlignVCenter | Qt::AlignRight, QString("%1 ms").arg(v, 0, 'f', 2));
    }
    p.setPen(QPen(theme::text, 1));
    p.drawLine(QPointF(mark, top + 1), QPointF(mark, top + 52));
    const QString caption = QString("budget %1 ms").arg(budget_, 0, 'g', 2);
    p.setPen(theme::textDim);
    p.drawText(QRectF(std::clamp(mark - 45, left, right - 90), 0, 90, 14), Qt::AlignCenter, caption);
}

// ------------------------------------------------------------ CapacityMeter
CapacityMeter::CapacityMeter(QWidget* parent) : QWidget(parent) { setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed); }

void CapacityMeter::set(double used, double peak, double capacity) {
    used_ = used;
    peak_ = peak;
    capacity_ = std::max(1.0, capacity);
    update();
}

void CapacityMeter::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF track(0, 3, width(), 8);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(0x141518));
    p.drawRoundedRect(track, 2, 2);
    const double k = std::clamp(used_ / capacity_, 0.0, 1.0);
    p.setBrush(k > 0.95 ? kLoading : theme::accent);
    if (used_ > 0) p.drawRoundedRect(QRectF(0, 3, std::max(2.0, width() * k), 8), 2, 2);
    if (peak_ > 0) {
        const qreal x = std::clamp(width() * peak_ / capacity_, 1.0, width() - 1.0);
        p.setPen(QPen(theme::text, 1.4));
        p.drawLine(QPointF(x, 0.5), QPointF(x, 13.5));
    }
}
} // namespace lab
