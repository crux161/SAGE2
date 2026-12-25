// SPDX-License-Identifier: MPL-2.0
#include "panels.hpp"
#include <QJsonDocument>
#include <QTreeWidgetItemIterator>
#include <QApplication>
#include <QButtonGroup>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDoubleSpinBox>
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
    QHash<Sage2Entity,QTreeWidgetItem*> items;
    for (const auto& e : entities) {
        auto item = new QTreeWidgetItem(QStringList{e.name, e.hasRenderable ? "Mesh" : "Empty"});
        items.insert(e.id,item);
        item->setData(0, Qt::UserRole, QVariant::fromValue<qulonglong>(e.id));
        item->setIcon(0, e.hasRenderable ? icon(Glyph::Mesh, theme::mesh) : icon(Glyph::Entity, theme::textDim));
        item->setForeground(1, theme::textFaint);
        item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsEditable);
        item->setToolTip(0, QString("Entity #%1\nPosition (%2, %3, %4)").arg(e.id)
            .arg(e.transform.position.x, 0, 'f', 3).arg(e.transform.position.y, 0, 'f', 3).arg(e.transform.position.z, 0, 'f', 3));
        if (e.id == selection) current = item;
    }
    for (const auto& e : entities) {
        auto* item=items.value(e.id);
        auto* parent=items.value(e.parent,root_);
        parent->addChild(item); parent->setExpanded(true);
    }
    root_->setExpanded(true);
    root_->setText(1, QString::number(entities.size()));
    root_->setForeground(1, theme::textFaint);
    tree_->setCurrentItem(current);
    footer_->setText(QString("%1 entities  ·  %2 renderable").arg(entities.size())
        .arg(std::count_if(entities.begin(), entities.end(), [](const EntityView& e) { return e.hasRenderable; })));
    syncing_ = false;
}

void Outliner::setTitle(const QString& title) {
    syncing_ = true;
    root_->setText(0, title);
    syncing_ = false;
}
QString Outliner::title() const { return root_->text(0); }

void Outliner::select(Sage2Entity entity) {
    syncing_ = true;
    for (QTreeWidgetItemIterator it(tree_); *it; ++it)
        if (*it!=root_ && (*it)->data(0,Qt::UserRole).toULongLong()==entity) tree_->setCurrentItem(*it);
    if (!entity) tree_->setCurrentItem(nullptr);
    syncing_ = false;
}

void Outliner::beginRename() {
    if (auto item = tree_->currentItem(); item && item != root_) tree_->editItem(item, 0);
}

int Outliner::entityCount() const {
    int count=0;
    for (QTreeWidgetItemIterator it(tree_);*it;++it) if (*it!=root_) ++count;
    return count;
}

void Outliner::filter(const QString& text) {
    for (QTreeWidgetItemIterator it(tree_);*it;++it)
        if (*it!=root_) (*it)->setHidden(!text.isEmpty() && !(*it)->text(0).contains(text,Qt::CaseInsensitive));
    for (QTreeWidgetItemIterator it(tree_);*it;++it)
        if (!(*it)->isHidden()) for (auto* parent=(*it)->parent();parent;parent=parent->parent()) parent->setHidden(false);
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
    sourceMetadata_=new QTextEdit;
    sourceMetadata_->setReadOnly(true); sourceMetadata_->setMaximumHeight(160);
    sourceMetadata_->setPlaceholderText("Source metadata");
    v->addWidget(sourceMetadata_);

    auto transform = new Section("Transform", Glyph::Move, theme::accentHi);
    position_ = new Vec3Editor(0.05, 3);
    rotation_ = new Vec3Editor(1.0, 1);
    scale_ = new Vec3Editor(0.05, 3);
    transform->addRow("Position", position_);
    transform->addRow("Rotation", rotation_);
    transform->addRow("Scale", scale_);
    transform->addHeaderAction(toolButton(Glyph::Reset, "Reset transform", [this] {
        if (!transformReset || !entity_) return;
        Pose identity{};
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

    pbrSection_ = new Section("Material (PBR, Glass & Emission)", Glyph::Material, theme::material);
    matType_ = new QComboBox;
    matType_->addItems({"Standard PBR", "Checkerboard", "Glass (Beer-Lambert)"});
    baseColor_ = new Vec3Editor(0.02, 2);
    metallic_ = new QDoubleSpinBox;
    metallic_->setRange(0.0, 1.0);
    metallic_->setSingleStep(0.05);
    metallic_->setDecimals(2);
    roughness_ = new QDoubleSpinBox;
    roughness_->setRange(0.02, 1.0);
    roughness_->setSingleStep(0.05);
    roughness_->setDecimals(2);
    ior_ = new QDoubleSpinBox;
    ior_->setRange(1.0, 3.0);
    ior_->setSingleStep(0.05);
    ior_->setDecimals(2);
    absorptionColor_ = new Vec3Editor(0.05, 2);
    absorptionStrength_ = new QDoubleSpinBox;
    absorptionStrength_->setRange(0.0, 20.0);
    absorptionStrength_->setSingleStep(0.2);
    absorptionStrength_->setDecimals(2);
    emissionColor_ = new Vec3Editor(0.05, 2);
    emissionStrength_ = new QDoubleSpinBox;
    emissionStrength_->setRange(0.0, 50.0);
    emissionStrength_->setSingleStep(0.25);
    emissionStrength_->setDecimals(2);
    pbrSection_->addRow("Surface", matType_);
    pbrSection_->addRow("Base RGB", baseColor_);
    pbrSection_->addRow("Metallic", metallic_);
    pbrSection_->addRow("Roughness", roughness_);
    pbrSection_->addRow("IOR", ior_);
    pbrSection_->addRow("Absorb / Alt", absorptionColor_);
    pbrSection_->addRow("Absorb / Scale", absorptionStrength_);
    pbrSection_->addRow("Emit RGB", emissionColor_);
    pbrSection_->addRow("Emit Power", emissionStrength_);
    v->addWidget(pbrSection_);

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
    auto emitMaterial = [this] {
        if (syncing_ || !materialEdited || !materialHandle_) return;
        materialEdited(materialHandle_, currentMaterial());
    };
    baseColor_->changed = emitMaterial;
    absorptionColor_->changed = emitMaterial;
    emissionColor_->changed = emitMaterial;
    QObject::connect(matType_, &QComboBox::currentIndexChanged, this, emitMaterial);
    QObject::connect(metallic_, &QDoubleSpinBox::valueChanged, this, emitMaterial);
    QObject::connect(roughness_, &QDoubleSpinBox::valueChanged, this, emitMaterial);
    QObject::connect(ior_, &QDoubleSpinBox::valueChanged, this, emitMaterial);
    QObject::connect(absorptionStrength_, &QDoubleSpinBox::valueChanged, this, emitMaterial);
    QObject::connect(emissionStrength_, &QDoubleSpinBox::valueChanged, this, emitMaterial);
    QObject::connect(addRenderable_, &QPushButton::clicked, this, [this] {
        Sage2Renderable r{};
        for (const auto& a : assets_) {
            if (a.info.type == SAGE2_ASSET_MESH && !r.mesh) r.mesh = a.info.handle;
            if (a.info.type == SAGE2_ASSET_MATERIAL && !r.material) r.material = a.info.handle;
        }
        if (renderableChanged && entity_ && r.mesh && r.material) renderableChanged(entity_, r);
    });
}

void Inspector::showEntity(const EntityView& e, const std::vector<AssetView>& assets,
                           const Sage2MaterialParams* material) {
    syncing_ = true;
    entity_ = e.id;
    materialHandle_ = e.hasRenderable ? e.renderable.material : 0;
    assets_ = assets;
    name_->setText(e.name);
    entityId_->setText(QString("#%1").arg(e.id));
    entityKind_->setText(e.hasRenderable ? "Renderable entity" : "Empty entity");
    sourceMetadata_->setVisible(!e.metadata.isEmpty());
    QStringList sourceInfo;
    const auto meta=e.metadata["meta"].toObject();
    if (e.metadata.contains("object_key")) sourceInfo<<"Source object: "+e.metadata["object_key"].toString();
    if (e.metadata["kind"]=="scene") {
        sourceInfo<<"Imported scene";
        sourceInfo<<QString("Scene unit: %1 m").arg(e.metadata["coordinates"].toObject()["scene_meters_per_unit"].toDouble(1));
    }
    if (meta.contains("collider")) sourceInfo<<"Collider: "+meta["collider"].toObject()["shape"].toString();
    if (meta.contains("lod")) sourceInfo<<"LOD tier: "+QString::number(meta["lod"].toObject()["tier"].toInt());
    const auto shader=e.metadata["material"].toObject()["shader"].toString();
    if (!shader.isEmpty()) sourceInfo<<"Shader remap: "+shader;
    const auto properties=(e.metadata["kind"]=="scene" ? e.metadata : meta)["custom_properties"].toObject();
    for (auto it=properties.begin();it!=properties.end();++it) sourceInfo<<it.key()+": "+it.value().toVariant().toString();
    if (sourceInfo.isEmpty()) sourceInfo<<"Imported asset";
    sourceMetadata_->setPlainText(sourceInfo.join('\n'));
    updateTransform(e.transform);
    renderSection_->setVisible(e.hasRenderable);
    pbrSection_->setVisible(e.hasRenderable && material != nullptr);
    if (material) {
        matType_->setCurrentIndex(static_cast<int>(std::min<std::uint32_t>(material->flags, SAGE2_MAT_FLAG_GLASS)));
        baseColor_->setValue({material->base_color[0], material->base_color[1], material->base_color[2]});
        metallic_->setValue(material->metallic);
        roughness_->setValue(material->roughness);
        ior_->setValue(material->ior);
        absorptionColor_->setValue({material->absorption[0], material->absorption[1], material->absorption[2]});
        absorptionStrength_->setValue(material->absorption[3]);
        emissionColor_->setValue({material->emission[0], material->emission[1], material->emission[2]});
        emissionStrength_->setValue(material->emission[3]);
    }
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

void Inspector::updateTransform(const Pose& t) {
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

Pose Inspector::current() const {
    Pose t{};
    const auto p = position_->value(), s = scale_->value();
    t.position = {p[0], p[1], p[2]};
    t.scale = {static_cast<float>(s[0]), static_cast<float>(s[1]), static_cast<float>(s[2])};
    const auto euler = rotation_->value();
    const auto stored = toEuler(lastRotation_);
    bool same = true;
    for (std::size_t i = 0; i < 3; ++i) same = same && std::abs(euler[i] - stored[i]) < 0.05;
    t.rotation = same ? lastRotation_ : fromEuler(euler);
    lastRotation_ = t.rotation;
    return t;
}

Sage2MaterialParams Inspector::currentMaterial() const {
    Sage2MaterialParams m{};
    const auto bc = baseColor_->value();
    const auto ab = absorptionColor_->value();
    const auto em = emissionColor_->value();
    m.base_color[0] = std::clamp(static_cast<float>(bc[0]), 0.0f, 1.0f);
    m.base_color[1] = std::clamp(static_cast<float>(bc[1]), 0.0f, 1.0f);
    m.base_color[2] = std::clamp(static_cast<float>(bc[2]), 0.0f, 1.0f);
    m.base_color[3] = 1.0f;
    m.absorption[0] = std::clamp(static_cast<float>(ab[0]), 0.0f, 10.0f);
    m.absorption[1] = std::clamp(static_cast<float>(ab[1]), 0.0f, 10.0f);
    m.absorption[2] = std::clamp(static_cast<float>(ab[2]), 0.0f, 10.0f);
    m.absorption[3] = std::clamp(static_cast<float>(absorptionStrength_->value()), 0.0f, 20.0f);
    m.emission[0] = std::clamp(static_cast<float>(em[0]), 0.0f, 10.0f);
    m.emission[1] = std::clamp(static_cast<float>(em[1]), 0.0f, 10.0f);
    m.emission[2] = std::clamp(static_cast<float>(em[2]), 0.0f, 10.0f);
    m.emission[3] = std::clamp(static_cast<float>(emissionStrength_->value()), 0.0f, 50.0f);
    m.metallic = static_cast<float>(metallic_->value());
    m.roughness = static_cast<float>(roughness_->value());
    m.ior = std::clamp(static_cast<float>(ior_->value()), 1.0f, 3.0f);
    m.flags = static_cast<std::uint32_t>(std::clamp(matType_->currentIndex(), 0, 2));
    return m;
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

// ------------------------------------------------------- RenderSettingsPanel
RenderSettingsPanel::RenderSettingsPanel(QWidget* parent) : QWidget(parent) {
    auto layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    auto content = new QWidget;
    auto v = new QVBoxLayout(content);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);

    auto pt = new Section("Renderer & Path Tracer (M1 / M6 / M7)", Glyph::LookDev, theme::accentHi);
    renderMode_ = new QComboBox;
    renderMode_->addItems({"Raster Preview (M0.3)", "Reference Path Trace (M1)", "Hybrid RT OFF (M6/M7)", "Hybrid RT ON (M7)"});
    pt->addRow("Renderer", renderMode_);

    raysPerPixel_ = new QSpinBox;
    raysPerPixel_->setRange(1, 32);
    raysPerPixel_->setValue(2);
    pt->addRow("Rays / Pixel", raysPerPixel_);

    bouncesPerRay_ = new QSpinBox;
    bouncesPerRay_->setRange(1, 16);
    bouncesPerRay_->setValue(5);
    pt->addRow("Bounces / Ray", bouncesPerRay_);

    auto accRow = new QWidget;
    auto accL = new QHBoxLayout(accRow);
    accL->setContentsMargins(0, 0, 0, 0);
    accL->setSpacing(6);
    accumulate_ = new QCheckBox("Progressive");
    accumulate_->setChecked(true);
    auto resetBtn = new QPushButton("Reset");
    resetBtn->setObjectName("ghost");
    resetBtn->setFixedHeight(22);
    accL->addWidget(accumulate_, 1);
    accL->addWidget(resetBtn);
    pt->addRow("Accumulate", accRow);

    auto scaleRow = new QWidget;
    auto scaleL = new QHBoxLayout(scaleRow);
    scaleL->setContentsMargins(0, 0, 0, 0);
    scaleL->setSpacing(6);
    renderScale_ = new QSlider(Qt::Horizontal);
    renderScale_->setRange(25, 100);
    renderScale_->setValue(100);
    renderScaleLabel_ = label("100%", "mono");
    renderScaleLabel_->setMinimumWidth(36);
    scaleL->addWidget(renderScale_, 1);
    scaleL->addWidget(renderScaleLabel_);
    pt->addRow("Render Scale", scaleRow);
    v->addWidget(pt);

    auto diag = new Section("Look-Dev & Heatmaps", Glyph::Stats, theme::material);
    debugMode_ = new QComboBox;
    debugMode_->addItems({"Lit PBR", "AABB Heatmap", "Triangle Heatmap", "World Normals",
                          "Albedo", "Rough / Metal / Emit", "Depth"});
    diag->addRow("View Mode", debugMode_);

    aabbCutoff_ = new QSpinBox;
    aabbCutoff_->setRange(1, 10000);
    aabbCutoff_->setSingleStep(16);
    aabbCutoff_->setValue(160);
    diag->addRow("AABB Cutoff", aabbCutoff_);

    triCutoff_ = new QSpinBox;
    triCutoff_->setRange(1, 2000);
    triCutoff_->setSingleStep(8);
    triCutoff_->setValue(48);
    diag->addRow("Tri Cutoff", triCutoff_);

    tonemap_ = new QComboBox;
    tonemap_->addItems({"AgX Filmic", "ACES Filmic", "Reinhard", "Linear"});
    diag->addRow("Tonemap", tonemap_);

    exposure_ = new QDoubleSpinBox;
    exposure_->setRange(-6.0, 6.0);
    exposure_->setSingleStep(0.25);
    exposure_->setDecimals(2);
    exposure_->setSuffix(" EV");
    diag->addRow("Exposure", exposure_);

    skyIntensity_ = new QDoubleSpinBox;
    skyIntensity_->setRange(0.0, 5.0);
    skyIntensity_->setSingleStep(0.1);
    skyIntensity_->setDecimals(2);
    skyIntensity_->setValue(1.0);
    diag->addRow("Sky Intensity", skyIntensity_);
    v->addWidget(diag);

    auto postSec = new Section("Atmosphere & Post (M1)", Glyph::LookDev, theme::texture);
    denoise_ = new QCheckBox("À-Trous Edge Denoiser");
    denoise_->setChecked(true);
    postSec->addRow("Denoise", denoise_);
    autoExposure_ = new QCheckBox("Log-Luma Auto Exposure");
    postSec->addRow("Auto Exp", autoExposure_);
    fogEnabled_ = new QCheckBox("Height Volumetric Fog");
    fogEnabled_->setChecked(true);
    postSec->addRow("Fog", fogEnabled_);
    fogDensity_ = new QDoubleSpinBox;
    fogDensity_->setRange(0.0, 0.5);
    fogDensity_->setSingleStep(0.005);
    fogDensity_->setDecimals(3);
    fogDensity_->setValue(0.018);
    postSec->addRow("Fog Density", fogDensity_);
    fogFalloff_ = new QDoubleSpinBox;
    fogFalloff_->setRange(0.05, 4.0);
    fogFalloff_->setSingleStep(0.05);
    fogFalloff_->setDecimals(2);
    fogFalloff_->setValue(0.45);
    postSec->addRow("Fog Falloff", fogFalloff_);
    bloomIntensity_ = new QDoubleSpinBox;
    bloomIntensity_->setRange(0.0, 2.0);
    bloomIntensity_->setSingleStep(0.05);
    bloomIntensity_->setDecimals(2);
    bloomIntensity_->setValue(0.22);
    postSec->addRow("Bloom Gain", bloomIntensity_);
    bloomThreshold_ = new QDoubleSpinBox;
    bloomThreshold_->setRange(0.2, 10.0);
    bloomThreshold_->setSingleStep(0.1);
    bloomThreshold_->setDecimals(2);
    bloomThreshold_->setValue(1.60);
    postSec->addRow("Bloom Knee", bloomThreshold_);
    v->addWidget(postSec);

    auto atmoSec = new Section("Physical Sky & HUD (M4)", Glyph::LookDev, theme::accentHi);
    physicalSky_ = new QCheckBox("Hillaire Physical Sky LUT");
    atmoSec->addRow("Sky Model", physicalSky_);
    sunElevation_ = new QDoubleSpinBox;
    sunElevation_->setRange(-10.0, 89.0);
    sunElevation_->setSingleStep(2.0);
    sunElevation_->setDecimals(1);
    sunElevation_->setSuffix("°");
    sunElevation_->setValue(22.0);
    atmoSec->addRow("Sun Elev", sunElevation_);
    sunAzimuth_ = new QDoubleSpinBox;
    sunAzimuth_->setRange(0.0, 360.0);
    sunAzimuth_->setSingleStep(5.0);
    sunAzimuth_->setDecimals(1);
    sunAzimuth_->setSuffix("°");
    sunAzimuth_->setValue(35.0);
    atmoSec->addRow("Sun Azim", sunAzimuth_);
    sunIntensity_ = new QDoubleSpinBox;
    sunIntensity_->setRange(1.0, 80.0);
    sunIntensity_->setSingleStep(2.0);
    sunIntensity_->setDecimals(1);
    sunIntensity_->setValue(20.0);
    atmoSec->addRow("Sun Power", sunIntensity_);
    mieAnisotropy_ = new QDoubleSpinBox;
    mieAnisotropy_->setRange(-0.90, 0.95);
    mieAnisotropy_->setSingleStep(0.05);
    mieAnisotropy_->setDecimals(2);
    mieAnisotropy_->setValue(0.80);
    atmoSec->addRow("Mie g", mieAnisotropy_);
    aerialStrength_ = new QDoubleSpinBox;
    aerialStrength_->setRange(0.0, 2.0);
    aerialStrength_->setSingleStep(0.1);
    aerialStrength_->setDecimals(2);
    aerialStrength_->setValue(1.0);
    atmoSec->addRow("Aerial LUT", aerialStrength_);
    ditherEnabled_ = new QCheckBox("Triangular Blue-Noise Dither");
    ditherEnabled_->setChecked(true);
    atmoSec->addRow("Dithering", ditherEnabled_);
    hudEnabled_ = new QCheckBox("GPU Vector Text & SDF HUD");
    atmoSec->addRow("Overlay", hudEnabled_);
    v->addWidget(atmoSec);

    auto actions = new Section("Showcase, Splines & Shaders", Glyph::Shader, theme::shader);
    auto btnBox = new QWidget;
    auto bl = new QGridLayout(btnBox);
    bl->setContentsMargins(0, 2, 0, 2);
    bl->setSpacing(6);
    auto showcaseBtn = new QPushButton("Load Showcase");
    auto gltfBtn = new QPushButton("Import glTF...");
    auto hdrBtn = new QPushButton("Load HDR Sky...");
    auto reloadBtn = new QPushButton("Reload Shaders");
    auto splineRoadBtn = new QPushButton("Spawn Spline Track");
    auto splineTubeBtn = new QPushButton("Spawn Spline Tube");
    auto m6CourtyardBtn = new QPushButton("20M Courtyard (M6)");
    auto m7FirelitBtn = new QPushButton("Firelit Courtyard (M7)");
    for (auto b : {showcaseBtn, gltfBtn, hdrBtn, reloadBtn, splineRoadBtn, splineTubeBtn, m6CourtyardBtn, m7FirelitBtn}) {
        b->setObjectName("ghost");
        b->setCursor(Qt::PointingHandCursor);
    }
    bl->addWidget(showcaseBtn, 0, 0);
    bl->addWidget(gltfBtn, 0, 1);
    bl->addWidget(hdrBtn, 1, 0);
    bl->addWidget(reloadBtn, 1, 1);
    bl->addWidget(splineRoadBtn, 2, 0);
    bl->addWidget(splineTubeBtn, 2, 1);
    bl->addWidget(m6CourtyardBtn, 3, 0);
    bl->addWidget(m7FirelitBtn, 3, 1);
    actions->body()->addWidget(btnBox);
    v->addWidget(actions);

    auto ltSec = new Section("Hybrid Lighting & RT GI (M7)", Glyph::LookDev, theme::accentHi);
    rtToggle_ = new QCheckBox("Ray Tracing ON (Shadows · Refl · GI)");
    ltSec->addRow("Live RT", rtToggle_);
    lightingDebug_ = new QComboBox;
    lightingDebug_->addItems({"Lit Hybrid PBR", "Shadows", "GTAO", "Indirect GI", "Reflections",
                              "Motion Vectors", "PBR Validator", "Light Clusters", "SVGF Variance"});
    ltSec->addRow("M7 View", lightingDebug_);
    rainWetness_ = new QDoubleSpinBox;
    rainWetness_->setRange(0.0, 1.0);
    rainWetness_->setSingleStep(0.05);
    rainWetness_->setDecimals(2);
    rainWetness_->setValue(0.78);
    ltSec->addRow("Rain Wetness", rainWetness_);
    fireIntensity_ = new QDoubleSpinBox;
    fireIntensity_->setRange(0.0, 4.0);
    fireIntensity_->setSingleStep(0.1);
    fireIntensity_->setDecimals(2);
    fireIntensity_->setValue(1.25);
    ltSec->addRow("Fire Power", fireIntensity_);
    acescgToggle_ = new QCheckBox("ACEScg (AP1) Working Space");
    acescgToggle_->setChecked(true);
    ltSec->addRow("Color Space", acescgToggle_);
    ltBackend_ = statRow(ltSec, "RT Backend");
    ltModeSwitches_ = statRow(ltSec, "Switches / Realloc");
    ltLightsProbes_ = statRow(ltSec, "Lights / DDGI");
    ltPassTimings_ = statRow(ltSec, "M7 Pass Timings");
    v->addWidget(ltSec);

    auto vbSec = new Section("Visibility Buffer & VRAM Pages (M6)", Glyph::Gpu, theme::accent);
    visBufDebug_ = new QComboBox;
    visBufDebug_->addItems({"Lit PBR + Decals", "Meshlet Clusters", "Triangles", "DAG LOD Level",
                            "VRAM Page Residency", "HW vs SW Raster", "Micro-Displacement", "Clustered Decals"});
    vbSec->addRow("M6 View", visBufDebug_);
    vbVirtualTris_ = statRow(vbSec, "Virtual Tris");
    vbPages_ = statRow(vbSec, "VRAM Pages");
    vbEvicted_ = statRow(vbSec, "Stream / Evict");
    vbRasterSplit_ = statRow(vbSec, "HW / SW Clust");
    v->addWidget(vbSec);

    auto statsSec = new Section("Path Trace Telemetry", Glyph::Gpu, theme::ok);
    samples_ = statRow(statsSec, "Accumulated");
    renderExtent_ = statRow(statsSec, "Trace Target");
    tris_ = statRow(statsSec, "Triangles");
    bvhNodes_ = statRow(statsSec, "BVH Nodes");
    instances_ = statRow(statsSec, "Instances");
    skybox_ = statRow(statsSec, "HDR Skybox");
    reloads_ = statRow(statsSec, "Shader Reloads");
    v->addWidget(statsSec);
    v->addStretch(1);
    layout->addWidget(scroller(content));

    auto changed = [this] { emitSettings(); };
    QObject::connect(renderMode_, &QComboBox::currentIndexChanged, this, changed);
    QObject::connect(debugMode_, &QComboBox::currentIndexChanged, this, changed);
    QObject::connect(tonemap_, &QComboBox::currentIndexChanged, this, changed);
    QObject::connect(raysPerPixel_, &QSpinBox::valueChanged, this, changed);
    QObject::connect(bouncesPerRay_, &QSpinBox::valueChanged, this, changed);
    QObject::connect(accumulate_, &QCheckBox::toggled, this, changed);
    QObject::connect(aabbCutoff_, &QSpinBox::valueChanged, this, changed);
    QObject::connect(triCutoff_, &QSpinBox::valueChanged, this, changed);
    QObject::connect(exposure_, &QDoubleSpinBox::valueChanged, this, changed);
    QObject::connect(skyIntensity_, &QDoubleSpinBox::valueChanged, this, changed);
    QObject::connect(renderScale_, &QSlider::valueChanged, this, [this](int val) {
        renderScaleLabel_->setText(QString("%1%").arg(val));
        emitSettings();
    });
    auto postChanged = [this] { emitPostSettings(); };
    QObject::connect(denoise_, &QCheckBox::toggled, this, postChanged);
    QObject::connect(autoExposure_, &QCheckBox::toggled, this, postChanged);
    QObject::connect(fogEnabled_, &QCheckBox::toggled, this, postChanged);
    QObject::connect(fogDensity_, &QDoubleSpinBox::valueChanged, this, postChanged);
    QObject::connect(fogFalloff_, &QDoubleSpinBox::valueChanged, this, postChanged);
    QObject::connect(bloomIntensity_, &QDoubleSpinBox::valueChanged, this, postChanged);
    QObject::connect(bloomThreshold_, &QDoubleSpinBox::valueChanged, this, postChanged);
    QObject::connect(resetBtn, &QPushButton::clicked, this, [this] { if (resetAccumulation) resetAccumulation(); });
    QObject::connect(showcaseBtn, &QPushButton::clicked, this, [this] { if (loadShowcase) loadShowcase(); });
    QObject::connect(gltfBtn, &QPushButton::clicked, this, [this] { if (importGltf) importGltf(); });
    QObject::connect(hdrBtn, &QPushButton::clicked, this, [this] { if (loadSkybox) loadSkybox(); });
    QObject::connect(reloadBtn, &QPushButton::clicked, this, [this] { if (reloadShaders) reloadShaders(); });
    QObject::connect(splineRoadBtn, &QPushButton::clicked, this, [this] { if (spawnSplineTrack) spawnSplineTrack(); });
    QObject::connect(splineTubeBtn, &QPushButton::clicked, this, [this] { if (spawnSplineTube) spawnSplineTube(); });
    QObject::connect(m6CourtyardBtn, &QPushButton::clicked, this, [this] { if (loadCourtyardM6) loadCourtyardM6(); });
    QObject::connect(m7FirelitBtn, &QPushButton::clicked, this, [this] { if (loadFirelitCourtyardM7) loadFirelitCourtyardM7(); });
    QObject::connect(rtToggle_, &QCheckBox::toggled, this, [this](bool on) {
        if (!syncing_ && lightingRtToggled) lightingRtToggled(on);
    });
    auto ltChanged = [this] { emitLightingSettings(); };
    QObject::connect(lightingDebug_, &QComboBox::currentIndexChanged, this, ltChanged);
    QObject::connect(rainWetness_, &QDoubleSpinBox::valueChanged, this, ltChanged);
    QObject::connect(fireIntensity_, &QDoubleSpinBox::valueChanged, this, ltChanged);
    QObject::connect(acescgToggle_, &QCheckBox::toggled, this, ltChanged);
    QObject::connect(visBufDebug_, &QComboBox::currentIndexChanged, this, [this](int idx) {
        if (!syncing_ && visBufDebugChanged) visBufDebugChanged(static_cast<std::uint32_t>(std::max(0, idx)));
    });
    auto atmoChanged = [this] { emitAtmosphereSettings(); };
    QObject::connect(physicalSky_, &QCheckBox::toggled, this, atmoChanged);
    QObject::connect(ditherEnabled_, &QCheckBox::toggled, this, atmoChanged);
    QObject::connect(sunElevation_, &QDoubleSpinBox::valueChanged, this, atmoChanged);
    QObject::connect(sunAzimuth_, &QDoubleSpinBox::valueChanged, this, atmoChanged);
    QObject::connect(sunIntensity_, &QDoubleSpinBox::valueChanged, this, atmoChanged);
    QObject::connect(mieAnisotropy_, &QDoubleSpinBox::valueChanged, this, atmoChanged);
    QObject::connect(aerialStrength_, &QDoubleSpinBox::valueChanged, this, atmoChanged);
    QObject::connect(hudEnabled_, &QCheckBox::toggled, this, [this](bool on) {
        if (!syncing_ && hudToggled) hudToggled(on);
    });
}

QLabel* RenderSettingsPanel::statRow(Section* section, const QString& name) {
    auto value = new QLabel("—");
    value->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    value->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    section->addRow(name, value);
    return value;
}

void RenderSettingsPanel::setSettings(const Sage2RenderSettings& s) {
    syncing_ = true;
    renderMode_->setCurrentIndex(static_cast<int>(std::min<std::uint32_t>(s.render_mode, 3)));
    debugMode_->setCurrentIndex(static_cast<int>(std::min<std::uint32_t>(s.debug_mode, 6)));
    tonemap_->setCurrentIndex(static_cast<int>(std::min<std::uint32_t>(s.tonemap_mode, 3)));
    raysPerPixel_->setValue(static_cast<int>(std::clamp(s.rays_per_pixel, 1u, 32u)));
    bouncesPerRay_->setValue(static_cast<int>(std::clamp(s.bounces_per_ray, 1u, 16u)));
    accumulate_->setChecked(s.accumulate != 0);
    aabbCutoff_->setValue(static_cast<int>(std::clamp(s.aabb_heatmap_cutoff, 1u, 10000u)));
    triCutoff_->setValue(static_cast<int>(std::clamp(s.tri_heatmap_cutoff, 1u, 2000u)));
    exposure_->setValue(s.exposure_ev);
    skyIntensity_->setValue(s.sky_intensity);
    const int pct = std::clamp(static_cast<int>(std::round(s.render_scale * 100.0f)), 25, 100);
    renderScale_->setValue(pct);
    renderScaleLabel_->setText(QString("%1%").arg(pct));
    syncing_ = false;
}

void RenderSettingsPanel::emitSettings() {
    if (syncing_ || !settingsChanged) return;
    Sage2RenderSettings s{};
    s.render_mode = static_cast<std::uint32_t>(renderMode_->currentIndex());
    s.debug_mode = static_cast<std::uint32_t>(debugMode_->currentIndex());
    s.rays_per_pixel = static_cast<std::uint32_t>(raysPerPixel_->value());
    s.bounces_per_ray = static_cast<std::uint32_t>(bouncesPerRay_->value());
    s.accumulate = accumulate_->isChecked() ? 1u : 0u;
    s.aabb_heatmap_cutoff = static_cast<std::uint32_t>(aabbCutoff_->value());
    s.tri_heatmap_cutoff = static_cast<std::uint32_t>(triCutoff_->value());
    s.tonemap_mode = static_cast<std::uint32_t>(tonemap_->currentIndex());
    s.exposure_ev = static_cast<float>(exposure_->value());
    s.sky_intensity = static_cast<float>(skyIntensity_->value());
    s.render_scale = static_cast<float>(renderScale_->value()) * 0.01f;
    settingsChanged(s);
}

void RenderSettingsPanel::setPostSettings(const Sage2PostSettings& p) {
    syncing_ = true;
    denoise_->setChecked(p.denoise_enabled != 0);
    autoExposure_->setChecked(p.auto_exposure != 0);
    fogEnabled_->setChecked(p.fog_enabled != 0);
    fogDensity_->setValue(p.fog_density);
    fogFalloff_->setValue(p.fog_height_falloff);
    bloomIntensity_->setValue(p.bloom_intensity);
    bloomThreshold_->setValue(p.bloom_threshold);
    syncing_ = false;
}

void RenderSettingsPanel::emitPostSettings() {
    if (syncing_ || !postSettingsChanged) return;
    Sage2PostSettings p{};
    p.bloom_intensity = static_cast<float>(bloomIntensity_->value());
    p.bloom_threshold = static_cast<float>(bloomThreshold_->value());
    p.fog_density = static_cast<float>(fogDensity_->value());
    p.fog_height_falloff = static_cast<float>(fogFalloff_->value());
    p.denoise_enabled = denoise_->isChecked() ? 1u : 0u;
    p.auto_exposure = autoExposure_->isChecked() ? 1u : 0u;
    p.fog_enabled = fogEnabled_->isChecked() ? 1u : 0u;
    postSettingsChanged(p);
}

void RenderSettingsPanel::setAtmosphereSettings(const Sage2AtmosphereSettings& a) {
    syncing_ = true;
    physicalSky_->setChecked(a.enabled != 0);
    ditherEnabled_->setChecked(a.dither_enabled != 0);
    sunElevation_->setValue(a.sun_elevation_deg);
    sunAzimuth_->setValue(a.sun_azimuth_deg);
    sunIntensity_->setValue(a.sun_intensity);
    mieAnisotropy_->setValue(a.mie_anisotropy);
    aerialStrength_->setValue(a.aerial_strength);
    syncing_ = false;
}

void RenderSettingsPanel::setHudEnabled(bool enabled) {
    syncing_ = true;
    hudEnabled_->setChecked(enabled);
    syncing_ = false;
}

void RenderSettingsPanel::emitAtmosphereSettings() {
    if (syncing_ || !atmosphereChanged) return;
    Sage2AtmosphereSettings a{};
    a.enabled = physicalSky_->isChecked() ? 1u : 0u;
    a.dither_enabled = ditherEnabled_->isChecked() ? 1u : 0u;
    a.sun_azimuth_deg = static_cast<float>(sunAzimuth_->value());
    a.sun_elevation_deg = static_cast<float>(sunElevation_->value());
    a.sun_intensity = static_cast<float>(sunIntensity_->value());
    a.sun_disc_radius_deg = 0.54f;
    a.planet_radius_km = 6360.0f;
    a.atmosphere_thickness_km = 100.0f;
    a.camera_altitude_km = 0.1f;
    a.rayleigh_scale = 1.0f;
    a.mie_scale = 1.0f;
    a.mie_anisotropy = static_cast<float>(mieAnisotropy_->value());
    a.ozone_scale = 1.0f;
    a.aerial_strength = static_cast<float>(aerialStrength_->value());
    a.aerial_max_distance_km = 32.0f;
    a.dither_strength = 1.0f;
    atmosphereChanged(a);
}

void RenderSettingsPanel::refreshStats(const Sage2LookDevStats& st) {
    samples_->setText(QString("%1 spp").arg(st.accumulated_frames));
    renderExtent_->setText(st.render_width ? QString("%1 × %2").arg(st.render_width).arg(st.render_height) : "—");
    tris_->setText(QString::number(st.total_triangles));
    bvhNodes_->setText(QString::number(st.total_bvh_nodes));
    instances_->setText(QString::number(st.active_instances));
    skybox_->setText(st.skybox_width ? QString("%1 × %2 HDR").arg(st.skybox_width).arg(st.skybox_height) : "Procedural");
    reloads_->setText(QString::number(st.shader_reloads));
}

void RenderSettingsPanel::setVisBufDebugMode(std::uint32_t mode) {
    syncing_ = true;
    visBufDebug_->setCurrentIndex(static_cast<int>(std::min<std::uint32_t>(mode, 7u)));
    syncing_ = false;
}

void RenderSettingsPanel::refreshVisBufStats(const Sage2VisBufStats& st) {
    vbVirtualTris_->setText(st.total_virtual_triangles
        ? QString("%1M (%2 inst)").arg(static_cast<double>(st.total_virtual_triangles) / 1e6, 0, 'f', 2).arg(st.total_instances)
        : "—");
    vbPages_->setText(st.total_pages
        ? QString("%1 / %2 (%3 KiB)").arg(st.resident_pages).arg(st.total_pages).arg(st.vram_resident_bytes / 1024u)
        : "—");
    vbEvicted_->setText(QString("+%1 / -%2").arg(st.pages_streamed_in).arg(st.pages_evicted));
    vbRasterSplit_->setText(QString("%1 HW / %2 SW").arg(st.hw_raster_clusters).arg(st.sw_raster_clusters));
}

void RenderSettingsPanel::setLightingSettings(const Sage2LightingSettings& s) {
    syncing_ = true;
    lastLighting_ = s;
    rtToggle_->setChecked(s.rt_enabled != 0u);
    lightingDebug_->setCurrentIndex(static_cast<int>(std::min<std::uint32_t>(s.debug_mode, 8u)));
    rainWetness_->setValue(s.rain_wetness);
    fireIntensity_->setValue(s.fire_intensity_scale);
    acescgToggle_->setChecked(s.enable_acescg != 0u);
    syncing_ = false;
}

void RenderSettingsPanel::emitLightingSettings() {
    if (syncing_ || !lightingSettingsChanged) return;
    Sage2LightingSettings s = lastLighting_;
    if (s.ao_radius_m <= 0.0f) {
        s.enable_shadows = 1u; s.enable_gtao = 1u; s.enable_ssgi = 1u; s.enable_ssr = 1u;
        s.enable_ddgi_probes = 1u; s.enable_rt_shadows = 1u; s.enable_rt_reflections = 1u; s.enable_rt_gi = 1u;
        s.enable_svgf = 1u; s.enable_taa = 1u; s.enable_taau = 1u;
        s.gi_intensity = 1.15f; s.ao_radius_m = 1.8f; s.taa_blend_factor = 0.12f; s.taa_sharpen = 0.25f;
        s.svgf_temporal_alpha = 0.15f; s.render_scale_min = 0.65f;
    }
    s.rt_enabled = rtToggle_->isChecked() ? 1u : 0u;
    s.debug_mode = static_cast<std::uint32_t>(std::max(0, lightingDebug_->currentIndex()));
    s.rain_wetness = static_cast<float>(rainWetness_->value());
    s.fire_intensity_scale = static_cast<float>(fireIntensity_->value());
    s.enable_acescg = acescgToggle_->isChecked() ? 1u : 0u;
    lastLighting_ = s;
    lightingSettingsChanged(s);
}

void RenderSettingsPanel::refreshLightingStats(const Sage2LightingCaps& caps, const Sage2LightingStats& st) {
    ltBackend_->setText(caps.vk_ray_query_supported ? "HW RayQuery RTU" : "Compute SAH BVH");
    ltModeSwitches_->setText(QString("%1 sw / %2 realloc").arg(st.rt_mode_switches).arg(st.rt_switch_reallocs));
    ltLightsProbes_->setText(QString("%1 lights · %2/%3 probes").arg(st.active_lights).arg(st.active_probes).arg(st.probe_count));
    ltPassTimings_->setText(QString("G %1 · L %2 · D %3 · T %4 ms")
        .arg(st.last_gbuffer_ms, 0, 'f', 2).arg(st.last_lighting_ms, 0, 'f', 2)
        .arg(st.last_svgf_ms, 0, 'f', 2).arg(st.last_taa_ms, 0, 'f', 2));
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

// =========================================================== GameplayPanel
GameplayPanel::GameplayPanel(QWidget* parent) : QWidget(parent) {
    auto layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    auto content = new QWidget;
    auto v = new QVBoxLayout(content);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);

    auto pie = new Section("Play-In-Editor & C# Reload (M2)", Glyph::LookDev, theme::accentHi);
    stateLabel_ = label("Stopped (Edit Mode)", "mono");
    pie->addRow("Simulation", stateLabel_);

    auto btnRow = new QWidget;
    auto hl = new QHBoxLayout(btnRow);
    hl->setContentsMargins(0, 4, 0, 4);
    hl->setSpacing(6);
    playBtn_ = new QPushButton("Play (Jolt + C#)");
    playBtn_->setObjectName("primary");
    playBtn_->setCursor(Qt::PointingHandCursor);
    reloadBtn_ = new QPushButton("Hot-Reload C#");
    reloadBtn_->setCursor(Qt::PointingHandCursor);
    reloadBtn_->setEnabled(false);
    hl->addWidget(playBtn_, 1);
    hl->addWidget(reloadBtn_, 1);
    pie->body()->addWidget(btnRow);
    v->addWidget(pie);

    auto scripts = new Section("Generated Script Inspector (Roslyn)", Glyph::Shader, theme::shader);
    propsHost_ = new QWidget;
    propsLayout_ = new QVBoxLayout(propsHost_);
    propsLayout_->setContentsMargins(0, 2, 0, 2);
    propsLayout_->setSpacing(4);
    propsLayout_->addWidget(label("Press Play to load Roslyn-generated C# metadata.", "emptyHint"));
    scripts->body()->addWidget(propsHost_);
    v->addWidget(scripts);

    auto author = new Section("SQLite Asset DB & Export (Editor-Only)", Glyph::Folder, theme::mesh);
    dbLabel_ = label("SQLite DB ready", "mono");
    dbLabel_->setWordWrap(true);
    author->addRow("Asset DB", dbLabel_);
    auto gridHost = new QWidget;
    auto grid = new QGridLayout(gridHost);
    grid->setContentsMargins(0, 4, 0, 4);
    grid->setSpacing(6);
    auto bDragon = new QPushButton("Glass Dragon (OBJ)");
    auto bSave = new QPushButton("Save Scene");
    auto bOpen = new QPushButton("Open Scene");
    auto bCook = new QPushButton("Cook Manifest");
    grid->addWidget(bDragon, 0, 0);
    grid->addWidget(bCook, 0, 1);
    grid->addWidget(bSave, 1, 0);
    grid->addWidget(bOpen, 1, 1);
    author->body()->addWidget(gridHost);
    v->addWidget(author);
    v->addStretch(1);
    layout->addWidget(scroller(content));

    QObject::connect(playBtn_, &QPushButton::clicked, this, [this] { if (playToggled) playToggled(); });
    QObject::connect(reloadBtn_, &QPushButton::clicked, this, [this] { if (hotReload) hotReload(); });
    QObject::connect(bDragon, &QPushButton::clicked, this, [this] { if (loadGlassDragon) loadGlassDragon(); });
    QObject::connect(bSave, &QPushButton::clicked, this, [this] { if (saveScene) saveScene(); });
    QObject::connect(bOpen, &QPushButton::clicked, this, [this] { if (openScene) openScene(); });
    QObject::connect(bCook, &QPushButton::clicked, this, [this] { if (cookManifest) cookManifest(); });
}

void GameplayPanel::setPlaying(bool playing, int revision) {
    playBtn_->setText(playing ? "Stop (Restore Scene)" : "Play (Jolt + C#)");
    reloadBtn_->setEnabled(playing);
    stateLabel_->setText(playing ? QString("Playing · CoreCLR v%1 · Jolt 60Hz").arg(revision)
                                 : QString("Stopped (Edit Mode)"));
}

void GameplayPanel::setAssetDbSummary(const QString& summary) {
    dbLabel_->setText(summary);
}

void GameplayPanel::setScripts(const std::vector<ScriptTypeView>& scripts) {
    syncing_ = true;
    while (QLayoutItem* item = propsLayout_->takeAt(0)) {
        if (QWidget* w = item->widget()) w->deleteLater();
        delete item;
    }
    if (scripts.empty()) {
        propsLayout_->addWidget(label("Press Play to load Roslyn-generated C# metadata.", "emptyHint"));
        syncing_ = false;
        return;
    }
    for (const auto& st : scripts) {
        auto header = label(QString("%1  (id=0x%2)").arg(QString::fromUtf8(st.desc.name))
                                .arg(st.desc.type_id, 8, 16, QChar('0')), "badge");
        propsLayout_->addWidget(header);
        for (const auto& p : st.props) {
            auto row = new QWidget;
            auto rl = new QHBoxLayout(row);
            rl->setContentsMargins(0, 0, 0, 0);
            rl->setSpacing(8);
            rl->addWidget(new QLabel(QString::fromUtf8(p.desc.name)), 1);
            const std::uint32_t tid = st.desc.type_id;
            const std::uint32_t pidx = p.desc.property_index;
            if (p.desc.type == SAGE2_PROP_BOOL) {
                auto cb = new QCheckBox;
                cb->setChecked(p.value != 0.0f);
                QObject::connect(cb, &QCheckBox::toggled, this, [this, tid, pidx](bool on) {
                    if (!syncing_ && propertyEdited) propertyEdited(tid, pidx, on ? 1.0f : 0.0f);
                });
                rl->addWidget(cb);
            } else {
                auto sp = new QDoubleSpinBox;
                sp->setRange(p.desc.min_value, p.desc.max_value);
                sp->setSingleStep(p.desc.step_value > 0.0f ? p.desc.step_value : 0.1);
                sp->setDecimals(p.desc.type == SAGE2_PROP_INT ? 0 : 2);
                sp->setValue(p.value);
                QObject::connect(sp, &QDoubleSpinBox::valueChanged, this, [this, tid, pidx](double val) {
                    if (!syncing_ && propertyEdited) propertyEdited(tid, pidx, static_cast<float>(val));
                });
                rl->addWidget(sp);
            }
            propsLayout_->addWidget(row);
        }
    }
    syncing_ = false;
}

// ------------------------------------------------------------ TelemetryPanel
TelemetryPanel::TelemetryPanel(QWidget* parent) : QWidget(parent) {
    auto layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    auto content = new QWidget;
    auto v = new QVBoxLayout(content);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);

    auto pacingSec = new Section("Frame Pacing (M5)", Glyph::Stats, theme::ok);
    cpuPacing_ = row(pacingSec, "CPU p50/95/99");
    gpuPacing_ = row(pacingSec, "GPU p50/95/99");
    hitches_ = row(pacingSec, "Hitches (>33ms)");
    traceRing_ = row(pacingSec, "Trace Ring");
    v->addWidget(pacingSec);

    auto passSec = new Section("GPU Pass Timestamps", Glyph::Gpu, theme::accentHi);
    passTree_ = new QTreeWidget;
    passTree_->setHeaderLabels({"Pass", "Queue", "Bar", "GPU ms", "CPU ms"});
    passTree_->setRootIsDecorated(false);
    passTree_->setAlternatingRowColors(true);
    passTree_->setMinimumHeight(130);
    passTree_->setMaximumHeight(200);
    passTree_->setColumnWidth(0, 128);
    passTree_->setColumnWidth(1, 56);
    passTree_->setColumnWidth(2, 34);
    passTree_->setColumnWidth(3, 62);
    passTree_->setColumnWidth(4, 58);
    passSec->body()->addWidget(passTree_);
    v->addWidget(passSec);

    auto rgSec = new Section("Render Graph DAG", Glyph::LookDev, theme::material);
    rgPasses_ = row(rgSec, "Passes / Res");
    rgBarriers_ = row(rgSec, "Deps / Sync2");
    rgAliasing_ = row(rgSec, "Aliased Saved");
    rgCompile_ = row(rgSec, "Compile / Exec");
    v->addWidget(rgSec);

    auto memSec = new Section("VMA & GPU Resources", Glyph::Mesh, theme::texture);
    vmaResidency_ = row(memSec, "VMA Usage");
    stagingRing_ = row(memSec, "Staging Ring");
    pipeCache_ = row(memSec, "Pipeline Cache");
    deferredQ_ = row(memSec, "Deferred Free");
    v->addWidget(memSec);

    auto sysSec = new Section("Queues & Job System", Glyph::Shader, theme::shader);
    queueCaps_ = row(sysSec, "Vulkan Queues");
    faultCap_ = row(sysSec, "Timestamps/Fault");
    jobWorkers_ = row(sysSec, "Job Workers");
    jobCounters_ = row(sysSec, "Done / Steals");
    auto actions = new QWidget;
    auto al = new QHBoxLayout(actions);
    al->setContentsMargins(0, 4, 0, 2);
    al->setSpacing(6);
    auto btnGraph = new QPushButton("Graph JSON");
    auto btnTrace = new QPushButton("Trace JSON");
    auto btnReset = new QPushButton("Reset");
    for (auto* b : {btnGraph, btnTrace, btnReset}) {
        b->setObjectName("ghost");
        b->setCursor(Qt::PointingHandCursor);
        al->addWidget(b);
    }
    sysSec->body()->addWidget(actions);
    v->addWidget(sysSec);
    v->addStretch(1);
    layout->addWidget(scroller(content));

    QObject::connect(btnGraph, &QPushButton::clicked, this, [this] { if (exportGraphJson) exportGraphJson(); });
    QObject::connect(btnTrace, &QPushButton::clicked, this, [this] { if (exportTraceJson) exportTraceJson(); });
    QObject::connect(btnReset, &QPushButton::clicked, this, [this] { if (resetPacing) resetPacing(); });
}

QLabel* TelemetryPanel::row(Section* section, const QString& name) {
    auto value = label("—", "mono");
    section->addRow(name, value);
    return value;
}

void TelemetryPanel::refresh(const Sage2FramePacingStats& p,
                             const Sage2RenderGraphStats& rg,
                             const Sage2MemoryStats& mem,
                             const Sage2QueueCaps& q,
                             const Sage2JobStats& jobs,
                             const std::vector<Sage2GpuPassTiming>& passes) {
    cpuPacing_->setText(QString("%1 / %2 / %3 ms (max %4)")
        .arg(p.cpu_p50_ms, 0, 'f', 2).arg(p.cpu_p95_ms, 0, 'f', 2)
        .arg(p.cpu_p99_ms, 0, 'f', 2).arg(p.cpu_max_ms, 0, 'f', 2));
    gpuPacing_->setText(QString("%1 / %2 / %3 ms (last %4)")
        .arg(p.gpu_p50_ms, 0, 'f', 2).arg(p.gpu_p95_ms, 0, 'f', 2)
        .arg(p.gpu_p99_ms, 0, 'f', 2).arg(p.last_gpu_ms, 0, 'f', 2));
    hitches_->setText(QString("%1 / %2 frames").arg(p.hitch_count_33ms).arg(p.total_frames));
    traceRing_->setText(QString("%1 events (%2 ovr)").arg(p.trace_recorded).arg(p.trace_overwritten));

    rgPasses_->setText(QString("%1 passes · %2 res · %3 phys")
        .arg(rg.pass_count).arg(rg.resource_count).arg(rg.physical_slots));
    rgBarriers_->setText(QString("%1 deps · %2 barriers")
        .arg(rg.dependency_count).arg(rg.barrier_count));
    rgAliasing_->setText(QString("%1 reuses · %2 KiB saved")
        .arg(rg.aliased_reuses).arg(static_cast<double>(rg.bytes_saved) / 1024.0, 0, 'f', 1));
    rgCompile_->setText(QString("%1 µs / %2 µs")
        .arg(static_cast<double>(rg.compile_ns) * 1e-3, 0, 'f', 1)
        .arg(static_cast<double>(rg.execute_cpu_ns) * 1e-3, 0, 'f', 1));

    const double vmaMiB = static_cast<double>(mem.vma_usage_bytes) / (1024.0 * 1024.0);
    const double budMiB = static_cast<double>(mem.vma_budget_bytes) / (1024.0 * 1024.0);
    vmaResidency_->setText(QString("%1 / %2 MiB (%3 allocs)")
        .arg(vmaMiB, 0, 'f', 1).arg(budMiB, 0, 'f', 0).arg(mem.vma_allocation_count));
    stagingRing_->setText(QString("%1 / %2 KiB")
        .arg(static_cast<double>(mem.staging_used_bytes) / 1024.0, 0, 'f', 1)
        .arg(static_cast<double>(mem.staging_capacity_bytes) / 1024.0, 0, 'f', 0));
    pipeCache_->setText(QString("%1 KiB").arg(static_cast<double>(mem.pipeline_cache_bytes) / 1024.0, 0, 'f', 1));
    deferredQ_->setText(QString("%1 pending · %2 freed")
        .arg(mem.deferred_pending_count).arg(mem.deferred_reclaimed_total));

    queueCaps_->setText(QString("G:%1 C:%2(%3) T:%4(%5)")
        .arg(q.graphics_family)
        .arg(q.compute_family).arg(q.has_async_compute ? "async" : "shared")
        .arg(q.transfer_family).arg(q.has_dedicated_transfer ? "dma" : "shared"));
    faultCap_->setText(QString("TS:%1 (%2ns) · Fault:%3")
        .arg(q.has_timestamps ? "on" : "off")
        .arg(q.timestamp_period_ns, 0, 'f', 1)
        .arg(q.has_device_fault ? "EXT" : "std"));
    jobWorkers_->setText(QString("%1 workers · %2 live (peak %3)")
        .arg(jobs.worker_count).arg(jobs.live_tasks).arg(jobs.peak_live_tasks));
    jobCounters_->setText(QString("%1 done · %2 steals")
        .arg(jobs.completed).arg(jobs.steals));

    passTree_->clear();
    static constexpr const char* kQNames[] = {"Gfx", "Compute", "Xfer"};
    for (const auto& pt : passes) {
        auto* item = new QTreeWidgetItem(passTree_);
        item->setText(0, QString::fromUtf8(pt.name));
        item->setText(1, kQNames[pt.queue_kind % 3u]);
        item->setText(2, QString::number(pt.barrier_count));
        item->setText(3, QString::number(pt.gpu_ms, 'f', 3));
        item->setText(4, QString::number(pt.cpu_record_ms, 'f', 3));
    }
    passRows_ = static_cast<int>(passes.size());
}
} // namespace lab
