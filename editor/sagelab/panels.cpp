// SPDX-License-Identifier: MPL-2.0
#include "panels.hpp"
#include <QApplication>
#include <QButtonGroup>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QFontDatabase>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QRadialGradient>
#include <QScrollArea>
#include <QScrollBar>
#include <QSlider>
#include <QSpinBox>
#include <QStackedWidget>
#include <QTextEdit>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
#include <numbers>

namespace lab {
// ------------------------------------------------------------------- helpers
std::array<double, 3> toEuler(const Sage2Quat& q) {
    constexpr double deg = 180.0 / std::numbers::pi;
    const double sinr = 2 * (q.w * q.x + q.y * q.z), cosr = 1 - 2 * (q.x * q.x + q.y * q.y);
    const double sinp = 2 * (q.w * q.y - q.z * q.x);
    const double siny = 2 * (q.w * q.z + q.x * q.y), cosy = 1 - 2 * (q.y * q.y + q.z * q.z);
    const double pitch = std::abs(sinp) >= 1 ? std::copysign(std::numbers::pi / 2, sinp) : std::asin(sinp);
    return {std::atan2(sinr, cosr) * deg, pitch * deg, std::atan2(siny, cosy) * deg};
}

Sage2Quat fromEuler(const std::array<double, 3>& d) {
    constexpr double rad = std::numbers::pi / 180.0;
    const double cr = std::cos(d[0] * rad / 2), sr = std::sin(d[0] * rad / 2);
    const double cp = std::cos(d[1] * rad / 2), sp = std::sin(d[1] * rad / 2);
    const double cy = std::cos(d[2] * rad / 2), sy = std::sin(d[2] * rad / 2);
    return {static_cast<float>(sr * cp * cy - cr * sp * sy), static_cast<float>(cr * sp * cy + sr * cp * sy),
            static_cast<float>(cr * cp * sy - sr * sp * cy), static_cast<float>(cr * cp * cy + sr * sp * sy)};
}

namespace {
QWidget* strip(QHBoxLayout*& row) {
    auto w = new QWidget;
    w->setObjectName("strip");
    w->setAttribute(Qt::WA_StyledBackground);
    row = new QHBoxLayout(w);
    row->setContentsMargins(6, 4, 6, 4);
    row->setSpacing(4);
    return w;
}

QLineEdit* searchField(const QString& placeholder) {
    auto e = new QLineEdit;
    e->setObjectName("search");
    e->setPlaceholderText(placeholder);
    e->setClearButtonEnabled(true);
    e->addAction(icon(Glyph::Search, theme::textFaint), QLineEdit::LeadingPosition);
    return e;
}

QWidget* vsep() {
    auto w = new QWidget;
    w->setFixedWidth(1);
    w->setStyleSheet("background:#2b2d33;");
    return w;
}

QScrollArea* scroller(QWidget* content) {
    auto s = new QScrollArea;
    s->setWidget(content);
    s->setWidgetResizable(true);
    s->setFrameShape(QFrame::NoFrame);
    s->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    return s;
}

QPixmap badged(const AssetView& asset, int size, qreal dpr) {
    QPixmap pm = preview(typePreview(asset.info.type), asset.info.guid, size, dpr);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    const qreal b = size * 0.26;
    const QRectF badge(size - b - 3, size - b - 3, b, b);
    p.setPen(QPen(QColor(0x18191c), 1.5));
    p.setBrush(typeColor(asset.info.type));
    p.drawEllipse(badge);
    p.drawPixmap(badge.adjusted(b * 0.2, b * 0.2, -b * 0.2, -b * 0.2).toRect(),
                 pixmap(typeGlyph(asset.info.type), QColor(0x101114), static_cast<int>(b * 0.6), dpr));
    return pm;
}

void configureTiles(QListWidget* list, int iconSize) {
    list->setObjectName("tiles");
    list->setViewMode(QListView::IconMode);
    list->setIconSize({iconSize, iconSize});
    list->setGridSize({iconSize + 26, iconSize + 34});
    list->setResizeMode(QListView::Adjust);
    list->setMovement(QListView::Static);
    list->setUniformItemSizes(true);
    list->setWordWrap(true);
    list->setTextElideMode(Qt::ElideRight);
    list->setSpacing(2);
    list->setSelectionMode(QAbstractItemView::SingleSelection);
}
} // namespace

// ------------------------------------------------------------------ Outliner
Outliner::Outliner(QWidget* parent) : QWidget(parent) {
    auto layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    QHBoxLayout* row{};
    layout->addWidget(strip(row));
    auto search = searchField("Search entities");
    row->addWidget(search, 1);
    auto add = toolButton(Glyph::Plus, "Add entity");
    add->setPopupMode(QToolButton::InstantPopup);
    add->setStyleSheet("QToolButton::menu-indicator { image:none; }");
    auto addMenu = new QMenu(add);
    addMenu->addAction(icon(Glyph::Entity), "Empty Entity", this, [this] { if (addEmpty) addEmpty(); });
    addMenu->addAction(icon(Glyph::Mesh, theme::mesh), "Triangle Renderable", this, [this] { if (addRenderable) addRenderable(); });
    add->setMenu(addMenu);
    row->addWidget(add);

    tree_ = new QTreeWidget;
    tree_->setColumnCount(2);
    tree_->setHeaderHidden(true);
    tree_->setIndentation(14);
    tree_->setUniformRowHeights(true);
    tree_->setIconSize({16, 16});
    tree_->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed);
    tree_->header()->setStretchLastSection(false);
    tree_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    tree_->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    tree_->setContextMenuPolicy(Qt::CustomContextMenu);
    tree_->setStyleSheet("QTreeView::item { height:24px; }");
    root_ = new QTreeWidgetItem(tree_, {"Showcase Scene", ""});
    root_->setIcon(0, icon(Glyph::Scene, theme::accentHi));
    root_->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
    QFont bold = root_->font(0);
    bold.setWeight(QFont::DemiBold);
    root_->setFont(0, bold);
    root_->setExpanded(true);
    layout->addWidget(tree_, 1);

    footer_ = label({}, "dim");
    footer_->setContentsMargins(10, 4, 10, 5);
    footer_->setStyleSheet("background:#1b1c20; border-top:1px solid #18191c; color:#7c818c; font-size:11px;");
    layout->addWidget(footer_);

    QObject::connect(search, &QLineEdit::textChanged, this, [this](const QString& t) { filter(t); });
    QObject::connect(tree_, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem* item) {
        if (syncing_ || !selected) return;
        selected(item && item != root_ ? item->data(0, Qt::UserRole).toULongLong() : 0);
    });
    QObject::connect(tree_, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem* item, int column) {
        if (syncing_ || column != 0 || item == root_ || !renamed) return;
        renamed(item->data(0, Qt::UserRole).toULongLong(), item->text(0).trimmed());
    });
    QObject::connect(tree_, &QWidget::customContextMenuRequested, this, [this](const QPoint& pos) {
        QMenu menu;
        const bool entity = tree_->currentItem() && tree_->currentItem() != root_;
        menu.addAction(icon(Glyph::Entity), "Add Empty Entity", [this] { if (addEmpty) addEmpty(); });
        menu.addAction(icon(Glyph::Mesh, theme::mesh), "Add Triangle Renderable", [this] { if (addRenderable) addRenderable(); });
        menu.addSeparator();
        menu.addAction(icon(Glyph::Duplicate), "Duplicate", [this] { if (duplicate) duplicate(); })->setEnabled(entity);
        menu.addAction("Rename", [this] { beginRename(); })->setEnabled(entity);
        menu.addSeparator();
        menu.addAction(icon(Glyph::Trash), "Delete", [this] { if (remove) remove(); })->setEnabled(entity);
        menu.exec(tree_->viewport()->mapToGlobal(pos));
    });
}

void Outliner::setEntities(const std::vector<EntityView>& entities, Sage2Entity selection) {
    syncing_ = true;
    qDeleteAll(root_->takeChildren());
    QTreeWidgetItem* current{};
    for (const auto& e : entities) {
        auto item = new QTreeWidgetItem(root_, {e.name, e.hasRenderable ? "Mesh" : "Empty"});
        item->setData(0, Qt::UserRole, QVariant::fromValue<qulonglong>(e.id));
        item->setIcon(0, e.hasRenderable ? icon(Glyph::Mesh, theme::mesh) : icon(Glyph::Entity, theme::textDim));
        item->setForeground(1, theme::textFaint);
        item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsEditable);
        item->setToolTip(0, QString("Entity #%1\nPosition (%2, %3, %4)").arg(e.id)
            .arg(e.transform.position.x, 0, 'f', 3).arg(e.transform.position.y, 0, 'f', 3).arg(e.transform.position.z, 0, 'f', 3));
        if (e.id == selection) current = item;
    }
    root_->setExpanded(true);
    root_->setText(1, QString::number(entities.size()));
    root_->setForeground(1, theme::textFaint);
    tree_->setCurrentItem(current);
    footer_->setText(QString("%1 entities  ·  %2 renderable").arg(entities.size())
        .arg(std::count_if(entities.begin(), entities.end(), [](const EntityView& e) { return e.hasRenderable; })));
    syncing_ = false;
}

void Outliner::select(Sage2Entity entity) {
    syncing_ = true;
    for (int i = 0; i < root_->childCount(); ++i)
        if (root_->child(i)->data(0, Qt::UserRole).toULongLong() == entity) tree_->setCurrentItem(root_->child(i));
    if (!entity) tree_->setCurrentItem(nullptr);
    syncing_ = false;
}

void Outliner::beginRename() {
    if (auto item = tree_->currentItem(); item && item != root_) tree_->editItem(item, 0);
}

int Outliner::entityCount() const { return root_->childCount(); }

void Outliner::filter(const QString& text) {
    for (int i = 0; i < root_->childCount(); ++i)
        root_->child(i)->setHidden(!text.isEmpty() && !root_->child(i)->text(0).contains(text, Qt::CaseInsensitive));
}

// ----------------------------------------------------------------- Inspector
Inspector::Inspector(QWidget* parent) : QWidget(parent) {
    auto layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    pages_ = new QStackedWidget;
    layout->addWidget(pages_);

    // Empty state.
    auto empty = new QWidget;
    auto ev = new QVBoxLayout(empty);
    ev->addStretch(2);
    auto glyph = new QLabel;
    glyph->setPixmap(pixmap(Glyph::Select, theme::textFaint, 28, devicePixelRatioF()));
    glyph->setAlignment(Qt::AlignCenter);
    ev->addWidget(glyph);
    auto title = label("Nothing selected", "emptyTitle");
    title->setAlignment(Qt::AlignCenter);
    ev->addWidget(title);
    auto hint = label("Select an entity in the Outliner or an asset\nin the Content Browser to inspect it.", "emptyHint");
    hint->setAlignment(Qt::AlignCenter);
    ev->addWidget(hint);
    ev->addStretch(3);
    pages_->addWidget(empty);

    // Entity page.
    auto content = new QWidget;
    auto v = new QVBoxLayout(content);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);
    auto head = new QWidget;
    auto hl = new QHBoxLayout(head);
    hl->setContentsMargins(12, 12, 12, 12);
    hl->setSpacing(10);
    auto badge = new QLabel;
    badge->setFixedSize(34, 34);
    badge->setAlignment(Qt::AlignCenter);
    badge->setStyleSheet("background:#24456b; border:1px solid #2f5a8c; border-radius:7px;");
    badge->setPixmap(pixmap(Glyph::Entity, theme::accentHi, 18, devicePixelRatioF()));
    hl->addWidget(badge, 0, Qt::AlignTop);
    auto names = new QVBoxLayout;
    names->setSpacing(2);
    name_ = new QLineEdit;
    name_->setObjectName("nameEdit");
    names->addWidget(name_);
    auto meta = new QHBoxLayout;
    meta->setSpacing(8);
    entityId_ = label({}, "mono");
    entityKind_ = label({}, "dim");
    meta->addWidget(entityId_);
    meta->addWidget(entityKind_);
    meta->addStretch(1);
    names->addLayout(meta);
    hl->addLayout(names, 1);
    v->addWidget(head);

    auto transform = new Section("Transform", Glyph::Move, theme::accentHi);
    position_ = new Vec3Editor(0.05, 3);
    rotation_ = new Vec3Editor(1.0, 1);
    scale_ = new Vec3Editor(0.05, 3);
    transform->addRow("Position", position_);
    transform->addRow("Rotation", rotation_);
    transform->addRow("Scale", scale_);
    transform->addHeaderAction(toolButton(Glyph::Reset, "Reset transform", [this] {
        if (!transformReset || !entity_) return;
        Sage2Transform identity{};
        identity.rotation.w = 1;
        identity.scale = {1, 1, 1};
        identity.position = current().position;
        transformReset(entity_, identity);
    }));
    v->addWidget(transform);

    renderSection_ = new Section("Renderable", Glyph::Mesh, theme::mesh);
    mesh_ = new QComboBox;
    material_ = new QComboBox;
    renderSection_->addRow("Mesh", mesh_);
    renderSection_->addRow("Material", material_);
    v->addWidget(renderSection_);

    auto addHost = new QWidget;
    auto al = new QVBoxLayout(addHost);
    al->setContentsMargins(12, 12, 12, 12);
    addRenderable_ = new QPushButton(icon(Glyph::Plus), "  Add Renderable");
    addRenderable_->setObjectName("ghost");
    addRenderable_->setCursor(Qt::PointingHandCursor);
    al->addWidget(addRenderable_);
    v->addWidget(addHost);
    v->addStretch(1);
    pages_->addWidget(scroller(content));

    // Asset page.
    auto asset = new QWidget;
    auto av = new QVBoxLayout(asset);
    av->setContentsMargins(0, 0, 0, 0);
    av->setSpacing(0);
    auto stage = new QWidget;
    stage->setStyleSheet("background:#18191c;");
    auto sl = new QVBoxLayout(stage);
    sl->setContentsMargins(12, 16, 12, 12);
    assetPreview_ = new QLabel;
    assetPreview_->setAlignment(Qt::AlignCenter);
    sl->addWidget(assetPreview_);
    assetName_ = label({}, "emptyTitle");
    assetName_->setAlignment(Qt::AlignCenter);
    assetName_->setStyleSheet("color:#e8ecf2;");
    sl->addWidget(assetName_);
    assetType_ = new QLabel;
    assetType_->setAlignment(Qt::AlignCenter);
    sl->addWidget(assetType_);
    av->addWidget(stage);
    auto details = new Section("Asset", Glyph::Folder, theme::textDim);
    assetGuid_ = label({}, "mono");
    assetHandle_ = label({}, "mono");
    assetSize_ = new QLabel;
    assetUsers_ = new QLabel;
    assetUsers_->setWordWrap(true);
    for (auto l : {assetGuid_, assetHandle_}) l->setTextInteractionFlags(Qt::TextSelectableByMouse);
    details->addRow("GUID", assetGuid_);
    details->addRow("Handle", assetHandle_);
    details->addRow("Size", assetSize_);
    details->addRow("Used by", assetUsers_);
    av->addWidget(details);
    av->addStretch(1);
    pages_->addWidget(scroller(asset));

    // Wiring.
    for (auto editor : {position_, rotation_, scale_}) {
        editor->changed = [this] { if (!syncing_ && transformEdited && entity_) transformEdited(entity_, current()); };
        editor->committed = [this] { if (transformCommitted) transformCommitted(); };
    }
    QObject::connect(name_, &QLineEdit::editingFinished, this, [this] {
        if (renamed && entity_ && !name_->text().trimmed().isEmpty()) renamed(entity_, name_->text().trimmed());
    });
    auto bind = [this] {
        if (syncing_ || !renderableChanged || !entity_) return;
        renderableChanged(entity_, {mesh_->currentData().toULongLong(), material_->currentData().toULongLong()});
    };
    QObject::connect(mesh_, &QComboBox::currentIndexChanged, this, bind);
    QObject::connect(material_, &QComboBox::currentIndexChanged, this, bind);
    QObject::connect(addRenderable_, &QPushButton::clicked, this, [this] {
        Sage2Renderable r{};
        for (const auto& a : assets_) {
            if (a.info.type == SAGE2_ASSET_MESH && !r.mesh) r.mesh = a.info.handle;
            if (a.info.type == SAGE2_ASSET_MATERIAL && !r.material) r.material = a.info.handle;
        }
        if (renderableChanged && entity_ && r.mesh && r.material) renderableChanged(entity_, r);
    });
}

void Inspector::showEntity(const EntityView& e, const std::vector<AssetView>& assets) {
    syncing_ = true;
    entity_ = e.id;
    assets_ = assets;
    name_->setText(e.name);
    entityId_->setText(QString("#%1").arg(e.id));
    entityKind_->setText(e.hasRenderable ? "Renderable entity" : "Empty entity");
    updateTransform(e.transform);
    renderSection_->setVisible(e.hasRenderable);
    addRenderable_->parentWidget()->setVisible(!e.hasRenderable);
    auto fill = [&](QComboBox* box, Sage2AssetType type, Sage2AssetHandle selected) {
        box->clear();
        for (const auto& a : assets) {
            if (a.info.type != type) continue;
            box->addItem(icon(typeGlyph(type), typeColor(type)), a.name, QVariant::fromValue<qulonglong>(a.info.handle));
            if (a.info.handle == selected) box->setCurrentIndex(box->count() - 1);
        }
    };
    fill(mesh_, SAGE2_ASSET_MESH, e.renderable.mesh);
    fill(material_, SAGE2_ASSET_MATERIAL, e.renderable.material);
    pages_->setCurrentIndex(1);
    syncing_ = false;
}

void Inspector::updateTransform(const Sage2Transform& t) {
    const bool was = syncing_;
    syncing_ = true;
    position_->setValue({t.position.x, t.position.y, t.position.z});
    // Keep the user's Euler angles while they are the source of truth, so a
    // round trip through the quaternion does not flip equivalent angles.
    const auto q = t.rotation;
    if (q.x != lastRotation_.x || q.y != lastRotation_.y || q.z != lastRotation_.z || q.w != lastRotation_.w) {
        rotation_->setValue(toEuler(q));
        lastRotation_ = q;
    }
    scale_->setValue({t.scale.x, t.scale.y, t.scale.z});
    syncing_ = was;
}

Sage2Transform Inspector::current() const {
    Sage2Transform t{};
    const auto p = position_->value(), s = scale_->value();
    t.position = {static_cast<float>(p[0]), static_cast<float>(p[1]), static_cast<float>(p[2])};
    t.scale = {static_cast<float>(s[0]), static_cast<float>(s[1]), static_cast<float>(s[2])};
    const auto euler = rotation_->value();
    const auto stored = toEuler(lastRotation_);
    bool same = true;
    for (std::size_t i = 0; i < 3; ++i) same = same && std::abs(euler[i] - stored[i]) < 0.05;
    t.rotation = same ? lastRotation_ : fromEuler(euler);
    lastRotation_ = t.rotation;
    return t;
}

void Inspector::showAsset(const AssetView& a, const QStringList& users) {
    entity_ = 0;
    assetPreview_->setPixmap(badged(a, 132, devicePixelRatioF()));
    assetName_->setText(a.name);
    const auto color = typeColor(a.info.type);
    assetType_->setText(QString("<span style='color:%1; font-weight:600; letter-spacing:1px; font-size:10px;'>%2</span>")
        .arg(color.name(), typeName(a.info.type).toUpper()));
    assetGuid_->setText(hex(a.info.guid));
    assetHandle_->setText(hex(a.info.handle));
    assetSize_->setText(bytes(a.info.data.byte_size));
    assetUsers_->setText(users.isEmpty() ? QString("<span style='color:#62666f'>No entity references</span>") : users.join(", "));
    pages_->setCurrentIndex(2);
}

void Inspector::clear() {
    entity_ = 0;
    pages_->setCurrentIndex(0);
}

QDoubleSpinBox* Inspector::positionField(int axis) const { return position_->field(axis); }

// ------------------------------------------------------------ ContentBrowser
ContentBrowser::ContentBrowser(QWidget* parent) : QWidget(parent) {
    auto layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    QHBoxLayout* row{};
    layout->addWidget(strip(row));
    filter_ = new Segmented;
    filter_->add("All", Glyph::Folder);
    filter_->add("Meshes", Glyph::Mesh);
    filter_->add("Materials", Glyph::Material);
    filter_->add("Textures", Glyph::Texture);
    filter_->add("Shaders", Glyph::Shader);
    row->addWidget(filter_);
    row->addSpacing(6);
    search_ = searchField("Search assets");
    search_->setMaximumWidth(240);
    row->addWidget(search_, 1);
    row->addStretch(1);
    count_ = label({}, "dim");
    row->addWidget(count_);
    mode_ = new Segmented;
    mode_->addIconOnly(Glyph::Grid, "Tile view");
    mode_->addIconOnly(Glyph::List, "List view");
    row->addWidget(mode_);

    list_ = new QListWidget;
    configureTiles(list_, 72);
    layout->addWidget(list_, 1);

    filter_->changed = [this](int) { rebuild(); };
    mode_->changed = [this](int) { rebuild(); };
    QObject::connect(search_, &QLineEdit::textChanged, this, [this] { rebuild(); });
    QObject::connect(list_, &QListWidget::currentItemChanged, this, [this](QListWidgetItem* item) {
        if (item && selected) selected(item->data(Qt::UserRole).toULongLong());
    });
}

void ContentBrowser::setAssets(const std::vector<AssetView>& assets) {
    assets_ = assets;
    rebuild();
}

void ContentBrowser::rebuild() {
    const auto previous = list_->currentItem() ? list_->currentItem()->data(Qt::UserRole).toULongLong() : 0;
    const bool tiles = mode_->current() == 0;
    const QSignalBlocker block(list_);
    list_->clear();
    if (tiles) {
        configureTiles(list_, 72);
    } else {
        list_->setViewMode(QListView::ListMode);
        list_->setIconSize({22, 22});
        list_->setGridSize({});
        list_->setWordWrap(false);
        list_->setSpacing(0);
    }
    static constexpr Sage2AssetType filters[] = {0, SAGE2_ASSET_MESH, SAGE2_ASSET_MATERIAL, SAGE2_ASSET_TEXTURE, SAGE2_ASSET_SHADER};
    const auto type = filters[std::clamp(filter_->current(), 0, 4)];
    int shown = 0;
    for (const auto& a : assets_) {
        if (type && a.info.type != type) continue;
        if (!search_->text().isEmpty() && !a.name.contains(search_->text(), Qt::CaseInsensitive)) continue;
        auto item = new QListWidgetItem(list_);
        item->setIcon(QIcon(badged(a, tiles ? 72 : 22, devicePixelRatioF())));
        item->setText(tiles ? a.name : QString("%1\t%2  ·  %3").arg(a.name, typeName(a.info.type), bytes(a.info.data.byte_size)));
        item->setData(Qt::UserRole, QVariant::fromValue<qulonglong>(a.info.guid));
        item->setToolTip(QString("<b>%1</b><br>%2 · %3<br><span style='color:#9398a3'>GUID %4</span>")
            .arg(a.name, typeName(a.info.type), bytes(a.info.data.byte_size), hex(a.info.guid)));
        if (tiles) item->setTextAlignment(Qt::AlignHCenter | Qt::AlignTop);
        if (a.info.guid == previous) list_->setCurrentItem(item);
        ++shown;
    }
    count_->setText(QString("%1 of %2").arg(shown).arg(assets_.size()));
}

// ----------------------------------------------------------- MaterialLibrary
MaterialLibrary::MaterialLibrary(QWidget* parent) : QWidget(parent) {
    auto layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    QHBoxLayout* row{};
    layout->addWidget(strip(row));
    search_ = searchField("Search library");
    row->addWidget(search_);
    auto content = new QWidget;
    auto v = new QVBoxLayout(content);
    v->setContentsMargins(8, 6, 8, 8);
    v->setSpacing(4);
    for (auto [type, name] : std::initializer_list<std::pair<Sage2AssetType, const char*>>{
             {SAGE2_ASSET_MATERIAL, "MATERIALS"}, {SAGE2_ASSET_TEXTURE, "TEXTURES"}, {SAGE2_ASSET_SHADER, "SHADERS"}}) {
        auto caption = label(name, "caption");
        caption->setContentsMargins(2, 6, 0, 2);
        auto list = new QListWidget;
        configureTiles(list, 64);
        list->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        list->setStyleSheet("QListView { background:transparent; }");
        v->addWidget(caption);
        v->addWidget(list);
        QObject::connect(list, &QListWidget::itemClicked, this, [this](QListWidgetItem* item) {
            if (selected) selected(item->data(Qt::UserRole).toULongLong());
        });
        groups_.push_back({caption, list, type, QString(name)});
    }
    v->addStretch(1);
    layout->addWidget(scroller(content), 1);
    QObject::connect(search_, &QLineEdit::textChanged, this, [this](const QString& text) {
        for (auto& g : groups_)
            for (int i = 0; i < g.list->count(); ++i)
                g.list->item(i)->setHidden(!text.isEmpty() && !g.list->item(i)->text().contains(text, Qt::CaseInsensitive));
        fit();
    });
}

void MaterialLibrary::setAssets(const std::vector<AssetView>& assets) {
    for (auto& g : groups_) {
        g.list->clear();
        int n = 0;
        for (const auto& a : assets) {
            if (a.info.type != g.type) continue;
            auto item = new QListWidgetItem(QIcon(preview(typePreview(a.info.type), a.info.guid, 64, devicePixelRatioF())), a.name, g.list);
            item->setData(Qt::UserRole, QVariant::fromValue<qulonglong>(a.info.guid));
            item->setTextAlignment(Qt::AlignHCenter | Qt::AlignTop);
            item->setToolTip(QString("%1 · %2").arg(typeName(a.info.type), hex(a.info.guid)));
            ++n;
        }
        g.caption->setText(QString("%1  ·  %2").arg(g.title).arg(n));
    }
    fit();
}

void MaterialLibrary::resizeEvent(QResizeEvent* e) {
    QWidget::resizeEvent(e);
    fit();
}

void MaterialLibrary::fit() {
    for (auto& g : groups_) {
        int visible = 0;
        for (int i = 0; i < g.list->count(); ++i) visible += g.list->item(i)->isHidden() ? 0 : 1;
        const int perRow = std::max(1, (width() - 20) / g.list->gridSize().width());
        const int rows = std::max(1, (visible + perRow - 1) / perRow);
        g.list->setFixedHeight(rows * g.list->gridSize().height() + 6);
    }
}

// ------------------------------------------------------------------- Console
namespace {
const char* levelName(Sage2LogLevel l) { return l == SAGE2_LOG_ERROR ? "ERROR" : l == SAGE2_LOG_WARNING ? "WARN " : "INFO "; }
QColor levelColor(Sage2LogLevel l) { return l == SAGE2_LOG_ERROR ? theme::error : l == SAGE2_LOG_WARNING ? theme::warning : theme::accentHi; }
} // namespace

Console::Console(QWidget* parent) : QWidget(parent) {
    auto layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    QHBoxLayout* row{};
    layout->addWidget(strip(row));
    const Glyph glyphs[] = {Glyph::Info, Glyph::Warning, Glyph::Error};
    for (std::size_t i = 0; i < 3; ++i) {
        auto b = new QToolButton;
        b->setCheckable(true);
        b->setChecked(true);
        b->setIcon(icon(glyphs[i], levelColor(static_cast<Sage2LogLevel>(i))));
        b->setIconSize({14, 14});
        b->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        b->setCursor(Qt::PointingHandCursor);
        QObject::connect(b, &QToolButton::toggled, this, [this] { rebuild(); });
        levels_[i] = b;
        row->addWidget(b);
    }
    row->addSpacing(6);
    search_ = searchField("Filter output");
    search_->setMaximumWidth(260);
    row->addWidget(search_, 1);
    row->addStretch(1);
    autoScroll_ = new QCheckBox("Auto-scroll");
    autoScroll_->setChecked(true);
    row->addWidget(autoScroll_);
    row->addSpacing(4);
    row->addWidget(toolButton(Glyph::Copy, "Copy visible output", [this] { QApplication::clipboard()->setText(view_->toPlainText()); }));
    row->addWidget(toolButton(Glyph::Clear, "Clear console", [this] { entries_.clear(); rebuild(); }));

    view_ = new QTextEdit;
    view_->setReadOnly(true);
    view_->setLineWrapMode(QTextEdit::NoWrap);
    QFont mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    mono.setPixelSize(11);
    view_->setFont(mono);
    view_->document()->setDocumentMargin(8);
    view_->setStyleSheet("QTextEdit { background:#18191c; }");
    layout->addWidget(view_, 1);
    QObject::connect(search_, &QLineEdit::textChanged, this, [this] { rebuild(); });
    updateCounts();
}

void Console::append(Sage2LogLevel level, const QString& text) {
    entries_.push_back({QDateTime::currentDateTime(), level, text});
    if (visible(entries_.back())) appendHtml(entries_.back());
    updateCounts();
}

bool Console::visible(const Entry& e) const {
    const auto index = std::min<std::size_t>(static_cast<std::size_t>(e.level), 2);
    if (!levels_[index]->isChecked()) return false;
    return search_->text().isEmpty() || e.text.contains(search_->text(), Qt::CaseInsensitive);
}

void Console::appendHtml(const Entry& e) {
    view_->append(QString("<span style='color:#62666f'>%1</span>&nbsp;&nbsp;<span style='color:%2; font-weight:600'>%3</span>&nbsp;&nbsp;<span style='color:%4'>%5</span>")
        .arg(e.time.toString("HH:mm:ss.zzz"), levelColor(e.level).name(), QString(levelName(e.level)).replace(' ', "&nbsp;"),
             e.level == SAGE2_LOG_INFO ? theme::text.name() : levelColor(e.level).lighter(115).name(), e.text.toHtmlEscaped()));
    if (autoScroll_->isChecked()) view_->verticalScrollBar()->setValue(view_->verticalScrollBar()->maximum());
}

void Console::rebuild() {
    view_->clear();
    for (const auto& e : entries_) if (visible(e)) appendHtml(e);
    updateCounts();
}

void Console::updateCounts() {
    std::array<int, 3> counts{};
    for (const auto& e : entries_) ++counts[std::min<std::size_t>(static_cast<std::size_t>(e.level), 2)];
    const char* names[] = {"Info", "Warnings", "Errors"};
    for (std::size_t i = 0; i < 3; ++i) levels_[i]->setText(QString("%1  %2").arg(names[i]).arg(counts[i]));
}

// ------------------------------------------------------------- RendererPanel
RendererPanel::RendererPanel(QWidget* parent) : QWidget(parent) {
    auto layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    auto content = new QWidget;
    auto v = new QVBoxLayout(content);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);
    auto device = new Section("Device", Glyph::Gpu, theme::accentHi);
    device_ = row(device, "Adapter");
    api_ = row(device, "API");
    vendor_ = row(device, "Vendor");
    driver_ = row(device, "Driver");
    v->addWidget(device);
    auto caps = new Section("Capabilities", Glyph::Check, theme::ok);
    dynamic_ = feature(caps, "Dynamic rendering");
    sync2_ = feature(caps, "Synchronization2");
    runtimeArray_ = feature(caps, "Bindless arrays");
    partial_ = feature(caps, "Partially bound");
    nonuniform_ = feature(caps, "Non-uniform index");
    portability_ = feature(caps, "Portability");
    v->addWidget(caps);
    auto frame = new Section("Frame", Glyph::Stats, theme::material);
    extent_ = row(frame, "Swapchain");
    fps_ = row(frame, "Frame rate");
    draws_ = row(frame, "Draw calls");
    frames_ = row(frame, "Presented");
    rebuilds_ = row(frame, "Rebuilds");
    attaches_ = row(frame, "Attaches");
    vma_ = row(frame, "GPU memory");
    v->addWidget(frame);
    auto validation = new Section("Validation", Glyph::Warning, theme::warning);
    validation_ = row(validation, "Layers");
    errors_ = row(validation, "Errors");
    warnings_ = row(validation, "Warnings");
    v->addWidget(validation);
    v->addStretch(1);
    layout->addWidget(scroller(content));
}

QLabel* RendererPanel::row(Section* section, const QString& name) {
    auto value = new QLabel("—");
    value->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    // Long values must not widen the panel past its scroll viewport.
    value->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    value->setTextInteractionFlags(Qt::TextSelectableByMouse);
    section->addRow(name, value);
    return value;
}

QLabel* RendererPanel::feature(Section* section, const QString& name) {
    auto value = row(section, name);
    value->setTextFormat(Qt::RichText);
    return value;
}

void RendererPanel::refresh(const Sage2GraphicsInfo& info, QSize extent, double fps, std::uint32_t draws) {
    auto yes = [](std::uint32_t on) {
        return on ? QString("<span style='color:%1'>●</span>&nbsp;Supported").arg(theme::ok.name())
                  : QString("<span style='color:%1'>○&nbsp;Unavailable</span>").arg(theme::textFaint.name());
    };
    device_->setText(QString::fromUtf8(info.device_name));
    api_->setText(QString("Vulkan %1.%2.%3").arg(info.api_version >> 22).arg((info.api_version >> 12) & 1023).arg(info.api_version & 4095));
    vendor_->setText(hex(info.vendor_id).right(4).prepend("0x"));
    driver_->setText(QString::number(info.driver_version));
    dynamic_->setText(yes(info.dynamic_rendering));
    sync2_->setText(yes(info.synchronization2));
    runtimeArray_->setText(yes(info.runtime_descriptor_array));
    runtimeArray_->setToolTip(QString("Up to %1 sampled images").arg(info.max_sampled_images));
    partial_->setText(yes(info.partially_bound));
    nonuniform_->setText(yes(info.nonuniform_sampled_images));
    portability_->setText(info.portability_subset ? QString("<span style='color:%1'>●</span>&nbsp;Subset").arg(theme::warning.name()) : yes(info.portability_enumeration));
    extent_->setText(QString("%1 × %2").arg(extent.width()).arg(extent.height()));
    fps_->setText(fps > 0 ? QString("%1 fps  ·  %2 ms").arg(fps, 0, 'f', 0).arg(1000.0 / fps, 0, 'f', 1) : "—");
    draws_->setText(QString::number(draws));
    frames_->setText(QString::number(info.frames));
    rebuilds_->setText(QString::number(info.swapchain_rebuilds));
    attaches_->setText(QString::number(info.surface_attaches));
    vma_->setText(bytes(info.vma_bytes));
    validation_->setText(info.validation_enabled ? (info.sync_validation ? "Core + synchronization" : "Core") : "Disabled");
    errors_->setText(QString::number(info.validation_errors));
    warnings_->setText(QString::number(info.validation_warnings));
    errors_->setStyleSheet(info.validation_errors ? "color:#ef5f5f;" : "");
    warnings_->setStyleSheet(info.validation_warnings ? "color:#e7b84b;" : "");
}

// -------------------------------------------------------------------- Sculpt
namespace {
const char* const kBrushes[] = {"Standard", "Clay", "Clay Build", "Move", "Smooth", "Inflate",
                                "Pinch", "Flatten", "Crease", "Mask", "Trim", "Hook"};
} // namespace

QPixmap brushPreview(int index, int size, qreal dpr) {
    QPixmap pm(QSize(size, size) * dpr);
    pm.setDevicePixelRatio(dpr);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF r(1, 1, size - 2, size - 2);
    // Neutral clay matcap.
    QRadialGradient clay(QPointF(size * 0.36, size * 0.3), size * 0.8);
    clay.setColorAt(0, QColor(0xd9d6d0));
    clay.setColorAt(0.5, QColor(0x8f8b84));
    clay.setColorAt(1, QColor(0x2c2a27));
    p.setPen(Qt::NoPen);
    p.setBrush(clay);
    p.drawEllipse(r);
    const qreal s = size;
    QPen light(QColor(255, 255, 255, 170), s * 0.07, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    QPen dark(QColor(0, 0, 0, 150), s * 0.07, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    auto stroke = [&](const QPainterPath& path, bool raised) {
        p.setBrush(Qt::NoBrush);
        p.setPen(raised ? dark : light);
        p.drawPath(path.translated(s * 0.025, s * 0.04));
        p.setPen(raised ? light : dark);
        p.drawPath(path);
    };
    QPainterPath path;
    switch (index % 12) {
    case 0: path.moveTo(s * .25, s * .62); path.cubicTo(s * .4, s * .35, s * .6, s * .7, s * .76, s * .4); stroke(path, true); break;
    case 1: case 2:
        for (int i = 0; i < 3; ++i) { QPainterPath b; b.addRoundedRect(QRectF(s * (.24 + i * .14), s * (.4 + (i % 2) * .08), s * .2, s * .14), 3, 3); stroke(b, true); }
        if (index % 12 == 2) { QPainterPath b; b.addRoundedRect(QRectF(s * .32, s * .28, s * .3, s * .12), 3, 3); stroke(b, true); }
        break;
    case 3: path.moveTo(s * .3, s * .6); path.lineTo(s * .7, s * .4); stroke(path, true);
        p.setPen(light); p.drawPolyline(QPolygonF{{s * .58, s * .36}, {s * .7, s * .4}, {s * .64, s * .52}}); break;
    case 4: { QRadialGradient g(QPointF(s * .5, s * .5), s * .28); g.setColorAt(0, QColor(255, 255, 255, 90)); g.setColorAt(1, QColor(255, 255, 255, 0)); p.setBrush(g); p.drawEllipse(QPointF(s * .5, s * .5), s * .28, s * .28); break; }
    case 5: { QRadialGradient g(QPointF(s * .46, s * .44), s * .22); g.setColorAt(0, QColor(255, 255, 255, 200)); g.setColorAt(.7, QColor(255, 255, 255, 40)); g.setColorAt(1, QColor(0, 0, 0, 0)); p.setBrush(g); p.drawEllipse(QPointF(s * .5, s * .5), s * .24, s * .24); break; }
    case 6: path.moveTo(s * .3, s * .38); path.lineTo(s * .5, s * .62); path.lineTo(s * .7, s * .38); stroke(path, false); break;
    case 7: path.moveTo(s * .22, s * .5); path.lineTo(s * .78, s * .5); p.setPen(QPen(QColor(255, 255, 255, 120), s * .16, Qt::SolidLine, Qt::FlatCap)); p.drawPath(path); break;
    case 8: path.moveTo(s * .25, s * .66); path.cubicTo(s * .4, s * .42, s * .58, s * .6, s * .74, s * .34);
        p.setPen(QPen(QColor(0, 0, 0, 190), s * .035, Qt::SolidLine, Qt::RoundCap)); p.drawPath(path);
        p.setPen(QPen(QColor(255, 255, 255, 110), s * .025)); p.drawPath(path.translated(-s * .03, -s * .02)); break;
    case 9: { p.setBrush(QColor(20, 20, 24, 170)); p.drawEllipse(QPointF(s * .45, s * .52), s * .2, s * .16); break; }
    case 10: { p.setBrush(QColor(0x6c6964)); p.drawChord(r, 200 * 16, 140 * 16); p.setPen(light); p.drawLine(QPointF(s * .14, s * .66), QPointF(s * .86, s * .66)); break; }
    case 11: path.moveTo(s * .38, s * .7); path.cubicTo(s * .3, s * .4, s * .6, s * .2, s * .8, s * .3); stroke(path, true); break;
    }
    return pm;
}

SculptShelf::SculptShelf(QWidget* parent) : QWidget(parent) {
    auto row = new QHBoxLayout(this);
    row->setContentsMargins(10, 8, 10, 8);
    row->setSpacing(12);

    auto current = new QVBoxLayout;
    current->setSpacing(4);
    currentPreview_ = new QLabel;
    currentPreview_->setFixedSize(72, 72);
    currentPreview_->setAlignment(Qt::AlignCenter);
    currentPreview_->setStyleSheet("background:#141518; border:1px solid #2e3036; border-radius:8px;");
    currentName_ = label({}, "emptyTitle");
    currentName_->setAlignment(Qt::AlignCenter);
    current->addWidget(currentPreview_, 0, Qt::AlignHCenter);
    current->addWidget(currentName_);
    current->addStretch(1);
    row->addLayout(current);
    row->addWidget(vsep());

    auto brushes = new QGridLayout;
    brushes->setSpacing(2);
    auto group = new QButtonGroup(this);
    for (int i = 0; i < 12; ++i) {
        auto b = new QToolButton;
        b->setCheckable(true);
        b->setAutoRaise(true);
        b->setIcon(QIcon(brushPreview(i, 34, devicePixelRatioF())));
        b->setIconSize({34, 34});
        b->setText(kBrushes[i]);
        b->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
        b->setFixedWidth(64);
        b->setCursor(Qt::PointingHandCursor);
        b->setStyleSheet("QToolButton { border:1px solid transparent; border-radius:6px; padding:3px; font-size:10px; color:#b9bdc6; }"
                         "QToolButton:hover { background:#2a2c32; } QToolButton:checked { background:#24456b; border-color:#3d8ef0; color:white; }");
        group->addButton(b, i);
        brushes->addWidget(b, i / 6, i % 6);
        if (i == 0) b->setChecked(true);
    }
    row->addLayout(brushes);
    row->addWidget(vsep());

    auto sliders = new QGridLayout;
    sliders->setHorizontalSpacing(8);
    sliders->setVerticalSpacing(6);
    auto addSlider = [&](int r, const QString& name, int lo, int hi, int value, auto apply) {
        sliders->addWidget(label(name, "propLabel"), r, 0);
        auto s = new QSlider(Qt::Horizontal);
        s->setRange(lo, hi);
        s->setValue(value);
        s->setMinimumWidth(140);
        auto v = label(QString::number(value), "mono");
        v->setFixedWidth(30);
        v->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        sliders->addWidget(s, r, 1);
        sliders->addWidget(v, r, 2);
        QObject::connect(s, &QSlider::valueChanged, this, [this, v, apply](int x) { v->setText(QString::number(x)); apply(x); emitChanged(); });
    };
    addSlider(0, "Draw Size", 1, 256, state_.size, [this](int x) { state_.size = x; });
    addSlider(1, "Focal Shift", -100, 100, state_.focalShift, [this](int x) { state_.focalShift = x; });
    addSlider(2, "Intensity", 0, 100, state_.intensity, [this](int x) { state_.intensity = x; });
    sliders->setRowStretch(3, 1);
    row->addLayout(sliders, 1);
    row->addWidget(vsep());

    auto modes = new QVBoxLayout;
    modes->setSpacing(6);
    auto addSub = new Segmented;
    addSub->add("Add", Glyph::Plus, "Build surface outward");
    addSub->add("Subtract", Glyph::Clear, "Carve surface inward");
    addSub->changed = [this](int i) { state_.subtract = i == 1; emitChanged(); };
    modes->addWidget(addSub);
    auto sym = new QHBoxLayout;
    sym->setSpacing(3);
    auto symLabel = new QLabel;
    symLabel->setPixmap(pixmap(Glyph::Symmetry, theme::textDim, 14, devicePixelRatioF()));
    symLabel->setToolTip("Symmetry");
    sym->addWidget(symLabel);
    const QColor axes[] = {theme::axisX, theme::axisY, theme::axisZ};
    for (std::size_t i = 0; i < 3; ++i) {
        auto b = new QToolButton;
        b->setText(QString("XYZ"[i]));
        b->setCheckable(true);
        b->setChecked(state_.symmetry[i]);
        b->setFixedSize(26, 22);
        b->setToolTip(QString("Mirror strokes across %1").arg("XYZ"[i]));
        b->setStyleSheet(QString("QToolButton { border:1px solid #2e3036; border-radius:4px; color:#9398a3; font-weight:700; background:#18191c; }"
                                 "QToolButton:checked { color:#101114; background:%1; border-color:%1; }").arg(axes[i].name()));
        QObject::connect(b, &QToolButton::toggled, this, [this, i](bool on) { state_.symmetry[i] = on; emitChanged(); });
        sym->addWidget(b);
    }
    sym->addStretch(1);
    modes->addLayout(sym);
    auto dyn = new QCheckBox("Dynamic size");
    dyn->setChecked(state_.dynamic);
    QObject::connect(dyn, &QCheckBox::toggled, this, [this](bool on) { state_.dynamic = on; emitChanged(); });
    modes->addWidget(dyn);
    auto lazy = new QCheckBox("Lazy mouse");
    QObject::connect(lazy, &QCheckBox::toggled, this, [this](bool on) { state_.lazyMouse = on; emitChanged(); });
    modes->addWidget(lazy);
    modes->addStretch(1);
    row->addLayout(modes);

    QObject::connect(group, &QButtonGroup::idClicked, this, [this](int id) {
        state_.brush = kBrushes[id];
        currentPreview_->setPixmap(brushPreview(id, 60, devicePixelRatioF()));
        emitChanged();
    });
    currentPreview_->setPixmap(brushPreview(0, 60, devicePixelRatioF()));
    currentName_->setText(state_.brush);
}

void SculptShelf::emitChanged() {
    currentName_->setText(state_.brush);
    if (changed) changed(state_);
}

SculptTools::SculptTools(QWidget* parent) : QWidget(parent) {
    auto layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    auto content = new QWidget;
    auto v = new QVBoxLayout(content);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);

    auto note = new QWidget;
    auto nl = new QHBoxLayout(note);
    nl->setContentsMargins(12, 10, 12, 10);
    nl->setSpacing(8);
    nl->addWidget(label("PREVIEW", "badge"), 0, Qt::AlignTop);
    auto text = label("Brush and tool settings are editor-side until editable mesh data lands in the engine.", "emptyHint");
    text->setWordWrap(true);
    nl->addWidget(text, 1);
    v->addWidget(note);

    auto buttons = [this](Section* section, std::initializer_list<const char*> names, int columns) {
        auto grid = new QGridLayout;
        grid->setSpacing(4);
        int i = 0;
        for (auto name : names) {
            auto b = new QPushButton(name);
            QObject::connect(b, &QPushButton::clicked, this, [this, n = QString(name).replace("&&", "&")] { if (action) action(n); });
            grid->addWidget(b, i / columns, i % columns);
            ++i;
        }
        section->body()->addLayout(grid);
    };

    auto geometry = new Section("Geometry", Glyph::Mesh, theme::mesh);
    auto sdiv = new QSlider(Qt::Horizontal);
    sdiv->setRange(1, 6);
    sdiv->setValue(1);
    geometry->addRow("Subdivision", sdiv);
    auto smooth = new QCheckBox("Smooth subdivision");
    smooth->setChecked(true);
    geometry->addRow({}, smooth);
    buttons(geometry, {"Divide", "Lower", "Higher", "Delete Lower"}, 2);
    v->addWidget(geometry);

    auto symmetry = new Section("Symmetry", Glyph::Symmetry, theme::accentHi);
    auto radial = new QSpinBox;
    radial->setRange(1, 64);
    radial->setValue(1);
    symmetry->addRow("Radial", radial);
    buttons(symmetry, {"Mirror", "Mirror && Weld"}, 2);
    v->addWidget(symmetry);

    auto masking = new Section("Masking", Glyph::Brush, theme::texture);
    buttons(masking, {"Clear", "Invert", "Grow", "Shrink", "Sharpen", "Blur"}, 2);
    v->addWidget(masking);

    auto remesh = new Section("Remesh", Glyph::Refresh, theme::material);
    auto target = new QSpinBox;
    target->setRange(1, 1000);
    target->setValue(10);
    target->setSuffix(" k polys");
    remesh->addRow("Target", target);
    auto adaptive = new QCheckBox("Adaptive density");
    adaptive->setChecked(true);
    remesh->addRow({}, adaptive);
    buttons(remesh, {"Remesh", "Project Detail"}, 2);
    v->addWidget(remesh);
    v->addStretch(1);
    layout->addWidget(scroller(content));
}
} // namespace lab
