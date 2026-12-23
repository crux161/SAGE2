// SPDX-License-Identifier: MPL-2.0
#include "world_panel.hpp"
#include <QCheckBox>
#include <QComboBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QRegularExpressionValidator>
#include <QScrollArea>
#include <QStyle>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>

namespace lab {
namespace {
constexpr const char* kFileFilter = "SAGE2 World (*.sage2world)";
constexpr quint64 kDefaultSeed = 0x5A6E2;

QScrollArea* scroller(QWidget* content) {
    auto s = new QScrollArea;
    s->setWidget(content);
    s->setWidgetResizable(true);
    s->setFrameShape(QFrame::NoFrame);
    s->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    return s;
}

// Sky, horizon and one recognisable silhouette per biome.
QPixmap vignette(std::uint32_t biome, bool enabled, qreal dpr) {
    constexpr qreal w = 48, h = 28;
    QPixmap pm(QSizeF(w * dpr, h * dpr).toSize());
    pm.setDevicePixelRatio(dpr);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    if (!enabled) p.setOpacity(0.35);
    QPainterPath clip;
    clip.addRoundedRect(QRectF(0, 0, w, h), 3, 3);
    p.setClipPath(clip);
    static const QColor sky[SAGE2_BIOME_COUNT][2] = {{0x5f9cc4, 0xcfe0e4}, {0x6f9a9c, 0xc5d6c0}, {0x4f7fb8, 0xc6d7ea}, {0x7d7f9c, 0xe8c09a}, {0x6a8fc0, 0xf0dcb4}};
    QLinearGradient g(0, 0, 0, h);
    g.setColorAt(0, sky[biome][0]);
    g.setColorAt(1, sky[biome][1]);
    p.fillRect(QRectF(0, 0, w, h), g);
    p.setPen(Qt::NoPen);
    switch (biome) {
    case SAGE2_BIOME_COAST: {
        p.fillRect(QRectF(0, 17, w, 11), QColor(0x2f6f8f));
        QPainterPath sand;
        sand.moveTo(0, h); sand.lineTo(0, 22); sand.cubicTo(16, 20, 26, 25, w, 26); sand.lineTo(w, h);
        p.fillPath(sand, QColor(0xd8c39a));
        p.setBrush(QColor(0x55606a));
        p.drawPolygon(QPolygonF{{33, 18}, {35, 11}, {39, 9}, {42, 18}});
        break;
    }
    case SAGE2_BIOME_FOREST:
        p.fillRect(QRectF(0, 22, w, 6), QColor(0x34523a));
        for (auto [x, s] : {std::pair{6.0, 13.0}, {15.0, 17.0}, {25.0, 14.0}, {34.0, 18.0}, {43.0, 13.0}}) {
            p.setBrush(s > 15 ? QColor(0x2c5a3a) : QColor(0x3d7049));
            p.drawPolygon(QPolygonF{{x, 24 - s}, {x + 5.5, 25}, {x - 5.5, 25}});
        }
        break;
    case SAGE2_BIOME_MOUNTAIN:
        p.setBrush(QColor(0x5d6b7c));
        p.drawPolygon(QPolygonF{{-4, 28}, {16, 6}, {36, 28}});
        p.setBrush(QColor(0x4a5767));
        p.drawPolygon(QPolygonF{{16, 28}, {34, 11}, {54, 28}});
        p.setBrush(QColor(0xf2f5f9));
        p.drawPolygon(QPolygonF{{16, 6}, {21.5, 12}, {17.5, 11}, {15, 13.5}, {12.5, 10.5}, {10.5, 12}});
        p.drawPolygon(QPolygonF{{34, 11}, {38, 14.6}, {34.6, 14}, {31, 14}});
        break;
    case SAGE2_BIOME_CITY:
        p.fillRect(QRectF(0, 24, w, 4), QColor(0x4b423e));
        p.setBrush(QColor(0x5a4a48));
        for (auto [x, y, bw] : {std::array{3.0, 15.0, 9.0}, {14.0, 11.0, 8.0}, {35.0, 14.0, 10.0}}) p.drawRect(QRectF(x, y, bw, 25 - y));
        p.setBrush(QColor(0x9c4a3c)); // pagoda
        for (int i = 0; i < 3; ++i) p.drawPolygon(QPolygonF{{23.0 + i * 1.2, 22.0 - i * 5}, {28.5, 18.5 - i * 5}, {34.0 - i * 1.2, 22.0 - i * 5}});
        p.drawRect(QRectF(26.5, 12, 4, 13));
        break;
    default:
        for (auto [x, y, s] : {std::array{16.0, 13.0, 11.0}, {37.0, 9.0, 7.0}, {36.0, 20.0, 5.0}}) {
            p.setBrush(QColor(0x7a6a5c));
            p.drawPolygon(QPolygonF{{x - s, y}, {x + s, y}, {x + s * 0.3, y + s}, {x - s * 0.2, y + s * 0.8}});
            p.setBrush(QColor(0x5f8f56));
            p.drawRoundedRect(QRectF(x - s, y - 2, s * 2, 3.4), 1.7, 1.7);
        }
        break;
    }
    return pm;
}

QPushButton* pushButton(const QString& text, const QString& name, const QString& tip, QHBoxLayout* row) {
    auto b = new QPushButton(text);
    b->setCursor(Qt::PointingHandCursor);
    b->setAccessibleName(name);
    b->setToolTip(tip);
    row->addWidget(b, 1);
    return b;
}
QLabel* valueLabel() {
    auto l = new QLabel("—");
    l->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred); // long values must not widen the panel
    l->setTextInteractionFlags(Qt::TextSelectableByMouse);
    return l;
}
QWidget* rowHost(QHBoxLayout*& row, int spacing = 6) {
    auto host = new QWidget;
    row = new QHBoxLayout(host);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(spacing);
    return host;
}
Section* section(const QString& title, Glyph glyph, const QColor& tint) {
    auto s = new Section(title, glyph, tint);
    s->grid()->setColumnMinimumWidth(0, 82); // one value column across the whole panel
    return s;
}
} // namespace

// --------------------------------------------------------- WorldStreamPanel
WorldStreamPanel::WorldStreamPanel(QWidget* parent) : QWidget(parent) {
    auto layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    auto strip = new QWidget;
    strip->setObjectName("strip");
    strip->setAttribute(Qt::WA_StyledBackground);
    auto s = new QHBoxLayout(strip);
    s->setContentsMargins(8, 4, 8, 4);
    s->setSpacing(8);
    mode_ = new Segmented;
    mode_->add("Teleport", Glyph::Entity, "Click the map to move the camera there");
    mode_->add("Brush", Glyph::Brush, "Click the map to apply the current override brush");
    mode_->add("Focus", Glyph::Focus, "Click the map to add a streaming focus, such as a remote player");
    mode_->changed = [this](int i) {
        map_->setClick(static_cast<WorldMap::Click>(i));
        if (clickChanged) clickChanged(static_cast<WorldMap::Click>(i));
    };
    s->addWidget(mode_);
    s->addWidget(toolButton(Glyph::World, "Show the whole world", [this] { map_->fit(); }));
    auto follow = toolButton(Glyph::Frame, "Follow the camera");
    follow->setCheckable(true);
    QObject::connect(follow, &QToolButton::toggled, this, [this](bool on) { map_->setFollow(on); });
    s->addWidget(follow);
    readout_ = label({}, "dim");
    readout_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    readout_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    s->addWidget(readout_, 1);
    layout->addWidget(strip);

    auto body = new QHBoxLayout;
    body->setContentsMargins(8, 8, 0, 8);
    body->setSpacing(12);
    map_ = new WorldMap;
    map_->readout = [this](const QString& text) { readout_->setText(text); };
    body->addWidget(map_, 4);
    auto legend = new WorldLegend;
    legend->setFixedWidth(158);
    body->addWidget(legend, 0, Qt::AlignTop);

    auto stats = new QWidget;
    statColumns_ = new QBoxLayout(QBoxLayout::LeftToRight, stats);
    statColumns_->setContentsMargins(0, 0, 12, 0);
    auto v = new QVBoxLayout;
    v->setSpacing(4);
    statColumns_->addLayout(v, 1);
    v->addWidget(label("Main-thread streaming", "propLabel"));
    budget_ = new BudgetBars;
    v->addWidget(budget_);
    v->addSpacing(4);
    QHBoxLayout* head = nullptr;
    auto headHost = rowHost(head);
    head->addWidget(label("Streaming pages", "propLabel"));
    head->addStretch(1);
    pagesText_ = new QLabel("—");
    head->addWidget(pagesText_);
    v->addWidget(headHost);
    pages_ = new CapacityMeter;
    v->addWidget(pages_);
    peakText_ = label("—", "dim");
    v->addWidget(peakText_);
    v->addStretch(1);
    auto column = new QVBoxLayout;
    statColumns_->addLayout(column, 1);
    auto grid = new QGridLayout;
    grid->setHorizontalSpacing(10);
    grid->setVerticalSpacing(5);
    grid->setColumnStretch(1, 1);
    drawn_ = row(grid, 0, "Drawn nodes", "Partition nodes in the current frame");
    resident_ = row(grid, 1, "Resident nodes", "Nodes in memory, of all nodes in the world");
    inflight_ = row(grid, 2, "In flight", "Nodes being read, decoded or committed");
    io_ = row(grid, 3, "Read latency", "Asynchronous read latency: median, 95th percentile and worst");
    stalls_ = row(grid, 4, "Budget stalls", "Commits postponed because the page pool was full");
    fallback_ = row(grid, 5, "Coarse frames", "Frames that drew a parent because a wanted child was not ready");
    foci_ = row(grid, 6, "Foci", "The camera plus every extra streaming focus");
    foliage_ = row(grid, 7, "Foliage", "Full tree meshes, impostor cards and grass tufts drawn");
    read_ = row(grid, 8, "Read", "Bytes read since the world was opened");
    column->addLayout(grid);
    column->addStretch(1);
    statScroll_ = scroller(stats);
    statScroll_->setMinimumWidth(264);
    body->addWidget(statScroll_, 5);
    layout->addLayout(body, 1);
    setOpen(false);
}

// Two columns of figures when there is room, one scrolling column otherwise.
void WorldStreamPanel::resizeEvent(QResizeEvent*) {
    const bool wide = width() >= 980;
    statColumns_->setDirection(wide ? QBoxLayout::LeftToRight : QBoxLayout::TopToBottom);
    statColumns_->setSpacing(wide ? 24 : 10);
    statScroll_->setMaximumWidth(wide ? 500 : 264);
}

QLabel* WorldStreamPanel::row(QGridLayout* grid, int line, const QString& name, const QString& tip) {
    auto caption = label(name, "propLabel");
    caption->setToolTip(tip);
    auto value = new QLabel("—");
    value->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    value->setToolTip(tip);
    grid->addWidget(caption, line, 0);
    grid->addWidget(value, line, 1);
    return value;
}

void WorldStreamPanel::setOpen(bool open) {
    mode_->setEnabled(open);
    if (open) return;
    budget_->set(0, 0, 0, worldStreamBudgetMs);
    pages_->set(0, 0, 1);
    for (auto l : {pagesText_, peakText_, drawn_, resident_, inflight_, io_, stalls_, fallback_, foci_, read_, foliage_}) l->setText("—");
}

void WorldStreamPanel::setClick(WorldMap::Click click) { mode_->setCurrent(static_cast<int>(click)); }

void WorldStreamPanel::setStats(const Sage2WorldStats& s) {
    budget_->set(s.main_ms_p50, s.main_ms_p95, s.main_ms_p99, worldStreamBudgetMs);
    pages_->set(s.resident_pages, s.peak_resident_pages, s.page_budget);
    auto mib = [](std::uint32_t pages) { return grouped(pages / 16.0); }; // 64 KiB pages
    pagesText_->setText(QString("%1 of %2 MiB").arg(mib(s.resident_pages), mib(s.page_budget)));
    peakText_->setText(QString("%1 of %2 pages, peak %3").arg(grouped(s.resident_pages), grouped(s.page_budget), grouped(s.peak_resident_pages)));
    drawn_->setText(grouped(s.drawn_nodes));
    resident_->setText(QString("%1 of %2").arg(grouped(s.resident_nodes), grouped(s.total_nodes)));
    inflight_->setText(QString::number(s.inflight_nodes));
    io_->setText(QString("%1 / %2 / %3 ms").arg(static_cast<double>(s.io_p50_ms), 0, 'f', 2).arg(static_cast<double>(s.io_p95_ms), 0, 'f', 2).arg(static_cast<double>(s.io_max_ms), 0, 'f', 2));
    stalls_->setText(grouped(static_cast<double>(s.budget_stalls)));
    fallback_->setText(grouped(static_cast<double>(s.coarse_fallback_frames)));
    foci_->setText(s.foci > 1 ? QString("Camera + %1").arg(s.foci - 1) : QString("Camera"));
    foliage_->setText(QString("%1 / %2 / %3").arg(grouped(s.foliage_meshes_drawn), grouped(s.impostors_drawn), grouped(s.grass_drawn)));
    read_->setText(QString("%1 MiB").arg(static_cast<double>(s.bytes_read) / 1048576.0, 0, 'f', 1));
}

// --------------------------------------------------------------- WorldPanel
WorldPanel::WorldPanel(QWidget* parent) : QWidget(parent) {
    auto layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    auto content = new QWidget;
    auto v = new QVBoxLayout(content);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);
    buildFile(v);
    buildNavigate(v);
    buildBrushes(v);
    buildSettings(v);
    v->addStretch(1);
    layout->addWidget(scroller(content));
    setOverrides({});
    setState(false, false, Tone::Idle, "Open a cooked world, or cook one from a seed.");
}

void WorldPanel::buildFile(QVBoxLayout* v) {
    auto s = section("World File", Glyph::World, theme::accentHi);
    QHBoxLayout* row = nullptr;
    auto fileRow = rowHost(row);
    path_ = new QLineEdit;
    path_->setAccessibleName("World file");
    browse_ = toolButton(Glyph::Folder, "Choose a world file", [this] {
        const auto file = QFileDialog::getOpenFileName(this, "Open World", QFileInfo(path()).absolutePath(), kFileFilter);
        if (!file.isEmpty()) setPath(file);
    });
    row->addWidget(path_, 1);
    row->addWidget(browse_);
    s->addRow("File", fileRow);
    seed_ = new QLineEdit(QString::number(kDefaultSeed, 16).toUpper());
    seed_->setValidator(new QRegularExpressionValidator(QRegularExpression("[0-9A-Fa-f]{1,16}"), seed_));
    seed_->setToolTip("Hexadecimal seed used by the next cook. The same seed always cooks the same world.");
    seed_->setAccessibleName("World seed");
    s->addRow("Seed", seed_);
    auto buttons = rowHost(row);
    open_ = pushButton("Open", "Open world", "Open this file and stream it into the viewport", row);
    cook_ = pushButton("Cook", "Cook world", "Generate the world from its seed into this file, replacing it, then open it", row);
    close_ = pushButton("Close", "Close world", "Stop streaming and return to the scene", row);
    s->body()->addWidget(buttons);
    notice_ = label({}, "notice");
    notice_->setWordWrap(true);
    s->body()->addWidget(notice_);
    v->addWidget(s);
    QObject::connect(path_, &QLineEdit::textChanged, this, [this](const QString& t) { path_->setToolTip(t); syncFile(); });
    QObject::connect(open_, &QPushButton::clicked, this, [this] { if (open) open(path()); });
    QObject::connect(cook_, &QPushButton::clicked, this, [this] { if (cook) cook(path(), seed_->text().toULongLong(nullptr, 16)); });
    QObject::connect(close_, &QPushButton::clicked, this, [this] { if (close) close(); });
}

void WorldPanel::buildNavigate(QVBoxLayout* v) {
    auto s = section("Navigate", Glyph::Move, theme::material);
    QHBoxLayout* row = nullptr;
    auto tiles = rowHost(row, 4);
    for (std::uint32_t i = 0; i < SAGE2_BIOME_COUNT; ++i) {
        auto b = new QToolButton;
        b->setObjectName("tile");
        b->setText(worldStations[i].name);
        QIcon art;
        for (qreal dpr : {1.0, 2.0}) {
            art.addPixmap(vignette(i, true, dpr));
            art.addPixmap(vignette(i, false, dpr), QIcon::Disabled);
        }
        b->setIcon(art);
        b->setIconSize({48, 28});
        b->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
        b->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        b->setMinimumWidth(50);
        b->setCheckable(true);
        b->setCursor(Qt::PointingHandCursor);
        b->setToolTip(QString("Teleport to the %1 biome, x %2 m").arg(QString(worldStations[i].name).toLower(), grouped(worldStations[i].x)));
        b->setAccessibleName(QString("Teleport to %1").arg(worldStations[i].name));
        // Checked means "the camera is in this biome", so a click never toggles it by itself.
        QObject::connect(b, &QToolButton::clicked, this, [this, b, i] { b->setChecked(!b->isChecked()); if (teleport) teleport(static_cast<int>(i)); });
        stations_[i] = b;
        row->addWidget(b, 1);
    }
    s->body()->insertWidget(0, tiles);
    position_ = new Vec3Editor(1.0, 2);
    static constexpr const char* axes[] = {"Camera x", "Camera y", "Camera z"};
    for (int i = 0; i < 3; ++i) {
        auto f = position_->field(i);
        f->setRange(-9.9e6, 9.9e6);
        f->setDecimals(3);
        f->setKeyboardTracking(false);
        f->setAccessibleName(axes[i]);
        quietWheel(f);
        f->setToolTip("Camera position in metres, stored as a 64-bit double. Type a value and press Return to go there.");
    }
    position_->changed = [this] { const auto p = position_->value(); if (goTo) goTo(p[0], p[1], p[2]); };
    position_->committed = [this] { for (int i = 0; i < 3; ++i) position_->field(i)->clearFocus(); };
    s->body()->addWidget(position_);
    auto grid = new QGridLayout;
    grid->setHorizontalSpacing(10);
    grid->setVerticalSpacing(5);
    grid->setColumnMinimumWidth(0, 82);
    grid->setColumnStretch(1, 1);
    s->body()->addLayout(grid);
    int line = 0;
    auto add = [&](const QString& name, QWidget* w) { grid->addWidget(label(name, "propLabel"), line, 0); grid->addWidget(w, line++, 1); };
    ground_ = valueLabel();
    add("Ground", ground_);
    surface_ = valueLabel();
    add("Surface", surface_);
    origin_ = valueLabel();
    origin_->setToolTip("The GPU works in 32-bit coordinates relative to this snapped origin, which follows the camera.");
    add("Render origin", origin_);
    flySpeed_ = new SliderField(2, 400, 1, 0, " m/s");
    flySpeed_->setValue(24);
    flySpeed_->setToolTip("Hold the right mouse button in the viewport and use W A S D Q E. Shift flies eight times faster, the wheel changes this speed.");
    flySpeed_->changed = [this](double x) { if (flySpeedChanged) flySpeedChanged(x); };
    add("Fly speed", flySpeed_);
    auto ground = new QCheckBox("Stay above ground");
    ground->setChecked(true);
    QObject::connect(ground, &QCheckBox::toggled, this, [this](bool on) { if (stayAboveGround) stayAboveGround(on); });
    add({}, ground);
    v->addWidget(s);
    live_.insert(live_.end(), {tiles, position_, flySpeed_, ground});
}

void WorldPanel::buildBrushes(QVBoxLayout* v) {
    auto s = section("Override Brushes", Glyph::Brush, theme::mesh);
    kind_ = new Segmented;
    const std::array<std::tuple<const char*, Glyph, const char*>, 5> kinds{{
        {"Raise", Glyph::Raise, "Add or remove height"}, {"Flatten", Glyph::Flatten, "Level the terrain to one height"},
        {"Clear", Glyph::ClearFoliage, "Remove foliage"}, {"Plant", Glyph::AddFoliage, "Add foliage"},
        {"Paint", Glyph::PaintBiome, "Blend towards a biome"}}};
    for (auto [text, glyph, tip] : kinds) {
        auto b = kind_->add(text, glyph, tip);
        b->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
        b->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        b->setAccessibleName(QString("%1 brush").arg(text));
    }
    kind_->changed = [this](int) { syncBrush(); if (brushChanged) brushChanged(); };
    s->body()->insertWidget(0, kind_);
    radius_ = new SliderField(5, 500, 1, 0, " m");
    radius_->setValue(60);
    radius_->spin()->setAccessibleName("Brush radius");
    radius_->changed = [this](double) { if (brushChanged) brushChanged(); };
    s->addRow("Radius", radius_);
    strength_ = new SliderField(-100, 100, 0.5, 1, " m");
    strength_->spin()->setAccessibleName("Brush strength");
    strength_->changed = [this](double x) { strengths_[static_cast<std::size_t>(kind_->current())] = x; if (brushChanged) brushChanged(); };
    strengthName_ = label("Strength", "propLabel");
    s->grid()->addWidget(strengthName_, 1, 0, Qt::AlignVCenter);
    s->grid()->addWidget(strength_, 1, 1);
    groundHeight_ = new QCheckBox("Use the height at the target");
    groundHeight_->setChecked(true);
    QObject::connect(groundHeight_, &QCheckBox::toggled, this, [this] { syncBrush(); });
    s->grid()->addWidget(groundHeight_, 2, 1);
    biomeName_ = label("Biome", "propLabel");
    biome_ = new QComboBox;
    for (const auto& st : worldStations) biome_->addItem(st.name);
    biome_->setCurrentIndex(SAGE2_BIOME_FOREST);
    biome_->setAccessibleName("Brush biome");
    quietWheel(biome_);
    s->grid()->addWidget(biomeName_, 3, 0, Qt::AlignVCenter);
    s->grid()->addWidget(biome_, 3, 1);
    target_ = valueLabel();
    s->grid()->addWidget(label("Target", "propLabel"), 4, 0, Qt::AlignVCenter);
    s->grid()->addWidget(target_, 4, 1);
    QHBoxLayout* row = nullptr;
    auto buttons = rowHost(row);
    apply_ = pushButton("Apply at Target", "Apply brush", "Apply once where the centre of the viewport meets the terrain", row);
    apply_->setProperty("primary", true);
    arm_ = pushButton("Paint on Click", "Paint on click", "While this is on, clicking the viewport or the map applies the brush", row);
    arm_->setCheckable(true);
    QObject::connect(apply_, &QPushButton::clicked, this, [this] { if (applyBrush) applyBrush(); });
    QObject::connect(arm_, &QPushButton::toggled, this, [this](bool on) { if (!syncing_ && armed) armed(on); });
    s->body()->addWidget(buttons);

    list_ = new QTreeWidget;
    list_->setAccessibleName("World overrides");
    list_->setColumnCount(4);
    list_->setHeaderLabels({"Override", "Radius", "At x, z", ""});
    list_->setRootIsDecorated(false);
    list_->setUniformRowHeights(true);
    list_->setTextElideMode(Qt::ElideRight);
    list_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list_->header()->setMinimumSectionSize(22);
    list_->header()->setStretchLastSection(false);
    list_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    list_->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    list_->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    list_->header()->setSectionResizeMode(3, QHeaderView::Fixed);
    list_->header()->resizeSection(3, 24);
    list_->setToolTip("Double-click an override to visit it");
    QObject::connect(list_, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* item) { if (visitOverride) visitOverride(item->data(0, Qt::UserRole).toULongLong()); });
    s->body()->addWidget(list_);
    empty_ = label("No overrides. They are layered over the cooked file, which never changes.", "dim");
    empty_->setWordWrap(true);
    s->body()->addWidget(empty_);
    clear_ = toolButton(Glyph::Trash, "Remove every override", [this] { if (clearOverrides) clearOverrides(); });
    s->addHeaderAction(clear_);
    v->addWidget(s);
    live_.insert(live_.end(), {kind_, radius_, biome_, groundHeight_, apply_, arm_, list_});
}

void WorldPanel::buildSettings(QVBoxLayout* v) {
    auto field = [this](Section* s, const QString& name, const QString& tip, SliderField* f) {
        f->setToolTip(tip);
        f->spin()->setAccessibleName(name);
        f->changed = [this](double) { emitSettings(); };
        s->addRow(name, f);
        live_.push_back(f);
        return f;
    };
    auto check = [this](Section* s, const QString& text, const QString& tip) {
        auto c = new QCheckBox(text);
        c->setToolTip(tip);
        c->setAccessibleName(text);
        s->body()->addWidget(c);
        live_.push_back(c);
        return c;
    };
    auto look = section("Look", Glyph::LookDev, theme::texture);
    rt_ = check(look, "Ray-traced lighting", "Switch hybrid ray tracing on or off");
    atmosphere_ = check(look, "Blend sky and grade per biome", "Sun, haze and colour grade follow the biome the camera is in");
    shadows_ = check(look, "Long-range terrain shadows", "Mountains shade the valleys beyond the shadow cascades");
    density_ = field(look, "Foliage", "Fraction of the scattered foliage that is drawn", new SliderField(0, 100, 1, 0, " %"));
    meshDistance_ = field(look, "Tree meshes", "Full geometry inside this distance, impostor cards beyond", new SliderField(0, 400, 1, 0, " m"));
    farDistance_ = field(look, "Tree cards", "Impostor cards end here", new SliderField(10, 4000, 10, 0, " m"));
    grass_ = field(look, "Grass", "Grass ends here", new SliderField(0, 200, 1, 0, " m"));
    v->addWidget(look);
    auto stream = section("Streaming", Glyph::Stats, theme::ok);
    detail_ = field(stream, "Detail", "Scales every refinement distance", new SliderField(0.5, 2.0, 0.05, 2, " ×"));
    commit_ = field(stream, "Commit limit", "Main-thread time a frame may spend committing nodes", new SliderField(0.1, 4.0, 0.1, 1, " ms"));
    pages_ = field(stream, "Page budget", "64 KiB pages reserved for streamed nodes. Growing it rebuilds the page pool.", new SliderField(256, 3500, 4, 0, "", true));
    inflight_ = field(stream, "Parallel loads", "Nodes that may load at the same time", new SliderField(1, 64, 1, 0, ""));
    grace_ = field(stream, "Keep unused", "Frames an unwanted node stays resident before it can be evicted", new SliderField(0, 600, 5, 0, " fr"));
    stream->addHeaderAction(toolButton(Glyph::Reset, "Restore the default world settings", [this] { if (resetSettings) resetSettings(); }));
    v->addWidget(stream);
    for (auto c : {atmosphere_, shadows_}) QObject::connect(c, &QCheckBox::toggled, this, [this] { emitSettings(); });
    QObject::connect(rt_, &QCheckBox::toggled, this, [this](bool on) { if (!syncing_ && rtToggled) rtToggled(on); });
}

void WorldPanel::setPath(const QString& path) {
    path_->setText(path);
    path_->setCursorPosition(static_cast<int>(path.size())); // the file name matters more than the volume
}
QString WorldPanel::path() const { return path_->text().trimmed(); }

void WorldPanel::setState(bool open, bool busy, Tone tone, const QString& notice) {
    isOpen_ = open;
    busy_ = busy;
    static constexpr const char* tones[] = {"idle", "busy", "ok", "error"};
    notice_->setProperty("tone", tones[static_cast<int>(tone)]);
    notice_->style()->polish(notice_);
    notice_->setText(notice);
    for (auto w : live_) w->setEnabled(open && !busy);
    if (!open) {
        for (auto l : {ground_, surface_, origin_, target_}) l->setText("—");
        for (auto b : stations_) b->setChecked(false);
        setArmed(false);
    }
    syncFile();
    syncBrush();
}

void WorldPanel::syncFile() {
    const bool exists = QFileInfo(path()).isFile();
    path_->setEnabled(!busy_);
    seed_->setEnabled(!busy_);
    browse_->setEnabled(!busy_);
    open_->setEnabled(!busy_ && exists);
    cook_->setEnabled(!busy_ && !path().isEmpty());
    close_->setEnabled(!busy_ && isOpen_);
    // The next useful step is the filled button.
    for (auto [b, primary] : {std::pair{open_, exists && !isOpen_}, {cook_, !exists && !isOpen_}}) {
        if (b->property("primary").toBool() == primary) continue;
        b->setProperty("primary", primary);
        b->style()->polish(b);
    }
}

void WorldPanel::syncBrush() {
    const auto kind = static_cast<std::uint32_t>(std::max(0, kind_->current()));
    if (kind == SAGE2_WORLD_OVERRIDE_RAISE) strength_->setSpec(-100, 100, 0.5, 1, " m");
    else if (kind == SAGE2_WORLD_OVERRIDE_FLATTEN) strength_->setSpec(-500, 1500, 1, 1, " m");
    else strength_->setSpec(0, 100, 1, 0, " %");
    strength_->setValue(strengths_[kind]);
    strengthName_->setText(kind == SAGE2_WORLD_OVERRIDE_RAISE ? "Height" : kind == SAGE2_WORLD_OVERRIDE_FLATTEN ? "Level" :
                           kind == SAGE2_WORLD_OVERRIDE_PAINT_BIOME ? "Blend" : "Amount");
    groundHeight_->setVisible(kind == SAGE2_WORLD_OVERRIDE_FLATTEN);
    biomeName_->setVisible(kind == SAGE2_WORLD_OVERRIDE_PAINT_BIOME);
    biome_->setVisible(kind == SAGE2_WORLD_OVERRIDE_PAINT_BIOME);
    strength_->setEnabled(isOpen_ && !busy_ && !(kind == SAGE2_WORLD_OVERRIDE_FLATTEN && groundHeight_->isChecked()));
}

WorldPanel::Brush WorldPanel::brush() const {
    Brush b;
    b.desc.kind = static_cast<std::uint32_t>(std::max(0, kind_->current()));
    b.desc.radius_m = static_cast<float>(radius_->value());
    b.desc.strength = static_cast<float>(b.desc.kind <= SAGE2_WORLD_OVERRIDE_FLATTEN ? strength_->value() : strength_->value() * 0.01);
    b.desc.biome = b.desc.kind == SAGE2_WORLD_OVERRIDE_PAINT_BIOME ? static_cast<std::uint32_t>(biome_->currentIndex()) : 0u;
    b.groundHeight = b.desc.kind == SAGE2_WORLD_OVERRIDE_FLATTEN && groundHeight_->isChecked();
    return b;
}

void WorldPanel::setArmed(bool on) {
    syncing_ = true;
    arm_->setChecked(on);
    syncing_ = false;
}
void WorldPanel::setRt(bool on) {
    syncing_ = true;
    rt_->setChecked(on);
    syncing_ = false;
}
void WorldPanel::setFlySpeed(double v) { flySpeed_->setValue(v); }

void WorldPanel::setPose(const Sage2WorldPosition& eye, const Sage2WorldPosition& origin, const Sage2WorldSurfaceSample& under) {
    bool editing = false;
    for (int i = 0; i < 3; ++i) editing |= position_->field(i)->hasFocus();
    if (!editing) position_->setValue({eye.x, eye.y, eye.z});
    ground_->setText(QString("%1 m, camera %2 m above").arg(grouped(under.height, 1), grouped(eye.y - under.height, 1)));
    const auto biome = under.dominant_biome % SAGE2_BIOME_COUNT;
    surface_->setText(QString("%1 %2%, slope %3°").arg(worldStations[biome].name).arg(std::lround(under.biome_weights[biome] * 100)).arg(std::lround(under.slope_deg)));
    origin_->setText(QString("%1, %2, %3").arg(grouped(origin.x), grouped(origin.y), grouped(origin.z)));
    for (std::uint32_t i = 0; i < SAGE2_BIOME_COUNT; ++i) stations_[i]->setChecked(i == biome);
}

void WorldPanel::setTarget(const std::optional<Sage2WorldPosition>& target, double distance) {
    target_->setText(target ? QString("%1, %2, %3 m away").arg(grouped(target->x), grouped(target->z), grouped(distance))
                            : QString("No terrain under the view centre"));
    apply_->setEnabled(isOpen_ && !busy_ && target.has_value());
}

void WorldPanel::setOverrides(const std::vector<WorldOverrideView>& overrides) {
    list_->clear();
    static constexpr Glyph glyphs[] = {Glyph::Raise, Glyph::Flatten, Glyph::ClearFoliage, Glyph::AddFoliage, Glyph::PaintBiome};
    for (const auto& o : overrides) {
        auto item = new QTreeWidgetItem(list_);
        item->setIcon(0, icon(glyphs[std::min<std::uint32_t>(o.desc.kind, 4)]));
        item->setText(0, worldOverrideTitle(o.desc));
        item->setText(1, QString("%1 m").arg(std::lround(o.desc.radius_m)));
        item->setText(2, QString("%1, %2").arg(grouped(o.desc.center.x), grouped(o.desc.center.z)));
        item->setData(0, Qt::UserRole, static_cast<qulonglong>(o.key));
        auto remove = toolButton(Glyph::Close, "Remove this override", [this, key = o.key] { if (removeOverride) removeOverride(key); });
        remove->setIconSize({12, 12});
        remove->setAccessibleName(QString("Remove %1").arg(worldOverrideTitle(o.desc)));
        list_->setItemWidget(item, 3, remove);
    }
    const int rows = std::min<int>(static_cast<int>(overrides.size()), 6);
    list_->setFixedHeight(28 + rows * 22);
    list_->setVisible(!overrides.empty());
    empty_->setVisible(overrides.empty());
    clear_->setEnabled(!overrides.empty());
    if (!overrides.empty()) list_->scrollToBottom();
}

void WorldPanel::setSettings(const Sage2WorldSettings& s) {
    syncing_ = true;
    settings_ = s;
    auto put = [](SliderField* f, float v) { f->setValue(static_cast<double>(v)); };
    put(detail_, s.detail); put(commit_, s.commit_budget_ms); put(density_, s.foliage_density * 100.0f);
    put(meshDistance_, s.foliage_mesh_distance_m); put(farDistance_, s.foliage_far_distance_m); put(grass_, s.grass_distance_m);
    inflight_->setValue(s.max_inflight_nodes); grace_->setValue(s.eviction_grace_frames); pages_->setValue(s.vram_page_budget);
    atmosphere_->setChecked(s.biome_atmosphere != 0);
    shadows_->setChecked(s.terrain_sun_shadows != 0);
    syncing_ = false;
}

void WorldPanel::emitSettings() {
    if (syncing_ || !settingsChanged) return;
    settings_.detail = static_cast<float>(detail_->value());
    settings_.commit_budget_ms = static_cast<float>(commit_->value());
    settings_.foliage_density = static_cast<float>(density_->value() * 0.01);
    settings_.foliage_mesh_distance_m = static_cast<float>(meshDistance_->value());
    settings_.foliage_far_distance_m = static_cast<float>(farDistance_->value());
    settings_.grass_distance_m = static_cast<float>(grass_->value());
    settings_.max_inflight_nodes = static_cast<std::uint32_t>(inflight_->value());
    settings_.eviction_grace_frames = static_cast<std::uint32_t>(grace_->value());
    settings_.vram_page_budget = static_cast<std::uint32_t>(pages_->value());
    settings_.biome_atmosphere = atmosphere_->isChecked() ? 1u : 0u;
    settings_.terrain_sun_shadows = shadows_->isChecked() ? 1u : 0u;
    settingsChanged(settings_);
}
} // namespace lab
