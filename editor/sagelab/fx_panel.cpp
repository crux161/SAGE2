// SPDX-License-Identifier: MPL-2.0
#include "fx_panel.hpp"
#include "theme.hpp"
#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QFontDatabase>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace lab {
namespace {
constexpr int kEffectRole = Qt::UserRole, kNameRole = Qt::UserRole + 1;
QString text(const char* s) { return QString::fromUtf8(s); }
QString techniqueLabel(const Sage2FxTechniqueInfo& t) { return text(t.label[0] ? t.label : t.name); }

double component(const FxUniform& u, std::uint32_t i) {
    switch (u.info.type) {
    case SAGE2_FX_TYPE_FLOAT: return static_cast<double>(u.value.as_float[i]);
    case SAGE2_FX_TYPE_INT: return u.value.as_int[i];
    default: return u.value.as_uint[i];
    }
}
Sage2FxValue encode(std::uint32_t type, double v) {
    Sage2FxValue out{};
    if (type == SAGE2_FX_TYPE_FLOAT) out.as_float[0] = static_cast<float>(v);
    else if (type == SAGE2_FX_TYPE_INT) out.as_int[0] = static_cast<std::int32_t>(std::lround(v));
    else out.as_uint[0] = static_cast<std::uint32_t>(std::max(0l, std::lround(v)));
    return out;
}
} // namespace

FxPanel::FxPanel(QWidget* parent) : QWidget(parent) {
    auto layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    auto content = new QWidget;
    auto v = new QVBoxLayout(content);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);

    auto s = new Section("Post Effects", Glyph::Shader, theme::shader);
    all_ = new QCheckBox("Apply effects to the image");
    all_->setChecked(true);
    all_->setToolTip("ReShade FX effects run after tone mapping, before the gizmo and HUD");
    connect(all_, &QCheckBox::toggled, this, [this](bool on) { if (!syncing_ && toggledAll) toggledAll(on); });
    s->body()->insertWidget(0, all_);

    list_ = new QTreeWidget;
    list_->setAccessibleName("Techniques");
    list_->setHeaderLabels({"Technique", "Effect", "GPU"});
    list_->setRootIsDecorated(false);
    list_->setUniformRowHeights(true);
    list_->setMinimumWidth(0);
    list_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    list_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list_->header()->setStretchLastSection(false);
    list_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    list_->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    list_->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    connect(list_, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem* item, int column) {
        if (syncing_ || column != 0 || !techniqueToggled) return;
        techniqueToggled(item->data(0, kEffectRole).toULongLong(), item->data(0, kNameRole).toString(), item->checkState(0) == Qt::Checked);
    });
    connect(list_, &QTreeWidget::currentItemChanged, this, [this] {
        syncButtons();
        if (!syncing_ && selected) selected(currentEffect());
    });
    s->body()->addWidget(list_);
    empty_ = label("No effects loaded. Add a .fx file to begin.", "dim");
    empty_->setWordWrap(true);
    s->body()->addWidget(empty_);

    auto tools = new QWidget;
    auto row = new QHBoxLayout(tools);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(4);
    auto add = new QPushButton("Add Effect…");
    add->setIcon(icon(Glyph::Plus));
    add->setAccessibleName("Add effect");
    connect(add, &QPushButton::clicked, this, [this] { if (addFile) addFile(); });
    row->addWidget(add);
    row->addStretch(1);
    up_ = toolButton(Glyph::Raise, "Run this technique earlier", [this] { move(-1); });
    down_ = toolButton(Glyph::Raise, "Run this technique later", [this] { move(1); });
    down_->setIcon(QIcon(pixmap(Glyph::Raise, theme::textDim, 16, devicePixelRatioF()).transformed(QTransform().rotate(180))));
    remove_ = toolButton(Glyph::Trash, "Unload this effect", [this] { if (unload && currentEffect()) unload(currentEffect()); });
    for (auto b : {up_, down_, remove_}) { b->setAccessibleName(b->toolTip()); row->addWidget(b); }
    s->body()->addWidget(tools);

    auto files = new QWidget;
    row = new QHBoxLayout(files);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(4);
    auto load = new QPushButton("Load…");
    auto save = new QPushButton("Save…");
    load->setAccessibleName("Load preset");
    save->setAccessibleName("Save preset");
    row->addWidget(label("Preset", "propLabel"));
    load->setToolTip("Apply a ReShade preset (.ini) to the loaded effects");
    save->setToolTip("Save technique order, switches and parameters as a ReShade preset (.ini)");
    connect(load, &QPushButton::clicked, this, [this] { if (loadPreset) loadPreset(); });
    connect(save, &QPushButton::clicked, this, [this] { if (savePreset) savePreset(); });
    for (auto b : {load, save}) row->addWidget(b, 1);
    auto reload = toolButton(Glyph::Refresh, "Recompile every effect (changed files recompile by themselves)", [this] { if (reloadAll) reloadAll(); });
    reload->setAccessibleName("Reload effects");
    row->addWidget(reload);
    s->body()->addWidget(files);
    stats_ = label("", "dim");
    stats_->setWordWrap(true);
    message_ = label("", "dim");
    message_->setWordWrap(true);
    s->body()->addWidget(stats_);
    s->body()->addWidget(message_);
    log_ = new QPlainTextEdit;
    log_->setReadOnly(true);
    log_->setAccessibleName("Compiler log");
    log_->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    log_->setMaximumHeight(110);
    log_->hide();
    s->body()->addWidget(log_);
    v->addWidget(s);

    parameters_ = new Section("Parameters", Glyph::Float, theme::accentHi);
    fieldHost_ = parameters_->body();
    v->addWidget(parameters_);
    v->addStretch(1);
    parameters_->hide();
    live_ = {all_, list_, tools, files, parameters_};

    auto scroll = new QScrollArea;
    scroll->setWidget(content);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    layout->addWidget(scroll);
    setTechniques({});
}

void FxPanel::setAvailable(bool available) {
    available_ = available;
    for (auto w : live_) w->setEnabled(available);
    if (!available) setMessage("This build has no ReShade FX compiler (vendor/reshade is missing).", true);
}

void FxPanel::setEnabledAll(bool on) {
    const QSignalBlocker block(all_);
    all_->setChecked(on);
}

Sage2FxEffect FxPanel::currentEffect() const {
    const auto item = list_->currentItem();
    return item ? item->data(0, kEffectRole).toULongLong() : SAGE2_FX_INVALID_EFFECT;
}

void FxPanel::select(Sage2FxEffect effect) {
    for (int i = 0; i < list_->topLevelItemCount(); ++i)
        if (list_->topLevelItem(i)->data(0, kEffectRole).toULongLong() == effect) { list_->setCurrentItem(list_->topLevelItem(i)); return; }
}

void FxPanel::setEffects(std::vector<FxEffect> effects) {
    effects_ = std::move(effects);
    QString failed;
    for (const auto& e : effects_) if (!e.info.compiled) failed += QString("%1\n%2\n").arg(text(e.info.name), e.log.trimmed());
    log_->setVisible(!failed.isEmpty());
    if (log_->toPlainText() != failed) log_->setPlainText(failed);
}

void FxPanel::setTechniques(std::vector<Sage2FxTechniqueInfo> techniques) {
    std::erase_if(techniques, [](const auto& t) { return t.hidden != 0; });
    const bool same = techniques.size() == techniques_.size() && std::equal(techniques.begin(), techniques.end(), techniques_.begin(), [](const auto& a, const auto& b) {
        return a.effect == b.effect && std::strcmp(a.name, b.name) == 0 && std::strcmp(a.label, b.label) == 0; });
    techniques_ = std::move(techniques);
    syncing_ = true;
    if (!same || techniques_.empty()) {
        const auto effect = currentEffect();
        const auto name = list_->currentItem() ? list_->currentItem()->data(0, kNameRole).toString() : QString();
        list_->clear();
        for (const auto& t : techniques_) {
            auto item = new QTreeWidgetItem(list_);
            item->setText(0, techniqueLabel(t));
            const auto owner = std::find_if(effects_.begin(), effects_.end(), [&](const auto& e) { return e.info.id == t.effect; });
            item->setText(1, owner != effects_.end() ? text(owner->info.name) : QString());
            item->setForeground(1, theme::textDim);
            item->setData(0, kEffectRole, QVariant::fromValue<qulonglong>(t.effect));
            item->setData(0, kNameRole, text(t.name));
            item->setToolTip(0, text(t.tooltip));
            item->setTextAlignment(2, Qt::AlignRight | Qt::AlignVCenter);
            if (t.effect == effect && text(t.name) == name) list_->setCurrentItem(item);
        }
        if (!list_->currentItem() && list_->topLevelItemCount()) list_->setCurrentItem(list_->topLevelItem(0));
        const int rows = std::clamp(list_->topLevelItemCount(), 1, 9);
        list_->setFixedHeight(list_->header()->sizeHint().height() + rows * std::max(20, list_->sizeHintForRow(0)) + 6);
        list_->setVisible(!techniques_.empty());
        empty_->setVisible(techniques_.empty());
    }
    for (int i = 0; i < list_->topLevelItemCount(); ++i) {
        const auto& t = techniques_[static_cast<std::size_t>(i)];
        auto item = list_->topLevelItem(i);
        item->setCheckState(0, t.enabled ? Qt::Checked : Qt::Unchecked);
        item->setText(2, t.enabled ? QString("%1 ms").arg(static_cast<double>(t.gpu_ms), 0, 'f', 2) : QString("—"));
    }
    syncing_ = false;
    syncButtons();
    if (!same && selected) selected(currentEffect());
}

void FxPanel::move(int by) {
    const int at = list_->indexOfTopLevelItem(list_->currentItem());
    if (at < 0 || at + by < 0 || at + by >= list_->topLevelItemCount() || !techniqueMoved) return;
    techniqueMoved(currentEffect(), list_->currentItem()->data(0, kNameRole).toString(), by);
}

void FxPanel::syncButtons() {
    const int at = list_->indexOfTopLevelItem(list_->currentItem());
    up_->setEnabled(at > 0);
    down_->setEnabled(at >= 0 && at + 1 < list_->topLevelItemCount());
    remove_->setEnabled(at >= 0);
}

void FxPanel::setStats(const Sage2FxStats& s) {
    stats_->setText(s.effects ? QString("%1 of %2 techniques on · %3 passes · %4 ms GPU · %5 MiB")
        .arg(s.enabled_techniques).arg(s.techniques).arg(s.passes).arg(static_cast<double>(s.gpu_ms), 0, 'f', 2)
        .arg(static_cast<double>(s.texture_bytes) / 1048576.0, 0, 'f', 1) : QString());
    stats_->setVisible(s.effects != 0);
}

void FxPanel::setMessage(const QString& message, bool error) {
    message_->setText(message);
    message_->setStyleSheet(error ? QString("color:%1").arg(theme::error.name()) : QString());
    message_->setVisible(!message.isEmpty());
}

// One editor per uniform, chosen from its type and ui_type annotation.
QWidget* FxPanel::field(std::uint32_t index, const FxUniform& u) {
    const auto type = u.info.type;
    const auto name = text(u.info.label[0] ? u.info.label : u.info.name), hint = text(u.info.type_hint);
    const auto effect = shown_;
    const auto send = [this, effect, index, type](std::uint32_t at, double v) { if (uniformChanged) uniformChanged(effect, index, at, encode(type, v), 1); };
    const auto count = std::min(u.info.components, 4u);
    if (type == SAGE2_FX_TYPE_BOOL && count == 1) {
        auto box = new QCheckBox;
        box->setChecked(u.value.as_uint[0] != 0);
        box->setAccessibleName(name);
        connect(box, &QCheckBox::toggled, this, [send](bool on) { send(0, on ? 1.0 : 0.0); });
        return box;
    }
    const auto items = text(u.info.items).split('\n', Qt::SkipEmptyParts);
    if (!items.isEmpty() && count == 1) {
        auto box = new QComboBox;
        box->addItems(items);
        box->setCurrentIndex(static_cast<int>(component(u, 0)));
        box->setAccessibleName(name);
        quietWheel(box);
        connect(box, &QComboBox::currentIndexChanged, this, [send](int i) { send(0, i); });
        return box;
    }
    if (hint == "color" && type == SAGE2_FX_TYPE_FLOAT && count >= 3) {
        auto button = new QPushButton;
        button->setAccessibleName(name);
        const auto unit = [&](std::uint32_t i) { return std::clamp(u.value.as_float[i], 0.0f, 1.0f); };
        const QColor color = QColor::fromRgbF(unit(0), unit(1), unit(2), count > 3 ? unit(3) : 1.0f);
        const auto paint = [button](const QColor& c) {
            button->setProperty("fxColor", c);
            button->setText(c.name().toUpper());
            button->setStyleSheet(QString("background:%1; color:%2; border:1px solid %3").arg(c.name(), c.lightnessF() > 0.5f ? "#111214" : "#f0f1f4", theme::border.name()));
        };
        paint(color);
        connect(button, &QPushButton::clicked, this, [this, button, paint, effect, index, count] {
            const auto c = QColorDialog::getColor(button->property("fxColor").value<QColor>(), this, "Choose Color", count > 3 ? QColorDialog::ShowAlphaChannel : QColorDialog::ColorDialogOptions{});
            if (!c.isValid()) return;
            paint(c);
            Sage2FxValue v{};
            v.as_float[0] = c.redF(); v.as_float[1] = c.greenF(); v.as_float[2] = c.blueF(); v.as_float[3] = c.alphaF();
            if (uniformChanged) uniformChanged(effect, index, 0, v, count);
        });
        return button;
    }
    const bool real = type == SAGE2_FX_TYPE_FLOAT;
    double lo = static_cast<double>(u.info.min_value), hi = static_cast<double>(u.info.max_value), step = static_cast<double>(u.info.step_value);
    if (lo >= hi) { // no range declared: one that holds the current and default values
        double reach = real ? 1.0 : 16.0;
        for (std::uint32_t i = 0; i < count; ++i) {
            const double initial = type == SAGE2_FX_TYPE_FLOAT ? static_cast<double>(u.info.default_value.as_float[i]) : type == SAGE2_FX_TYPE_INT ? u.info.default_value.as_int[i] : u.info.default_value.as_uint[i];
            reach = std::max({reach, std::abs(component(u, i)) * 2.0, std::abs(initial) * 4.0});
        }
        lo = type == SAGE2_FX_TYPE_UINT || type == SAGE2_FX_TYPE_BOOL ? 0.0 : -reach; hi = reach;
    }
    if (!real) step = std::max(1.0, std::round(step));
    else if (step <= 0.0) step = (hi - lo) / 200.0;
    const int decimals = real ? std::clamp(static_cast<int>(std::ceil(-std::log10(step))), 1, 5) : 0;
    auto host = new QWidget;
    auto column = new QVBoxLayout(host);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(3);
    for (std::uint32_t i = 0; i < count; ++i) {
        auto f = new SliderField(lo, hi, step, decimals, {});
        f->setValue(component(u, i));
        f->spin()->setAccessibleName(count > 1 ? QString("%1 %2").arg(name).arg("xyzw"[i]) : name);
        f->changed = [send, i](double x) { send(i, x); };
        column->addWidget(f);
    }
    return host;
}

void FxPanel::setUniforms(Sage2FxEffect effect, const QString& title, std::vector<FxUniform> uniforms) {
    shown_ = effect;
    if (fields_) { fields_->hide(); fields_->deleteLater(); fields_ = nullptr; }
    fields_ = new QWidget;
    auto grid = new QGridLayout(fields_);
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setHorizontalSpacing(8);
    grid->setVerticalSpacing(6);
    grid->setColumnStretch(1, 1);
    int row = 0;
    if (!title.isEmpty()) grid->addWidget(label(title, "dim"), row++, 0, 1, 3);
    QString category;
    for (std::uint32_t i = 0; i < uniforms.size(); ++i) {
        const auto& u = uniforms[i];
        if (u.info.engine_driven || text(u.info.type_hint) == "hidden") continue;
        if (const auto next = text(u.info.category); next != category) {
            category = next;
            if (!category.isEmpty()) { auto head = label(category); head->setStyleSheet("font-weight:600; margin-top:4px"); grid->addWidget(head, row++, 0, 1, 3); }
        }
        auto caption = label(text(u.info.label[0] ? u.info.label : u.info.name), "propLabel");
        caption->setWordWrap(true);
        caption->setFixedWidth(96);
        auto editor = field(i, u);
        const auto tip = text(u.info.tooltip);
        caption->setToolTip(tip);
        editor->setToolTip(tip);
        auto reset = toolButton(Glyph::Reset, "Back to the effect's default", [this, effect, i] { if (uniformReset) uniformReset(effect, i); });
        reset->setAccessibleName(QString("Reset %1").arg(caption->text()));
        grid->addWidget(caption, row, 0, Qt::AlignVCenter);
        grid->addWidget(editor, row, 1);
        grid->addWidget(reset, row++, 2, Qt::AlignTop);
    }
    if (row <= 1) grid->addWidget(label("This effect declares no parameters.", "dim"), row, 0, 1, 3);
    fieldHost_->addWidget(fields_);
    parameters_->setVisible(effect != SAGE2_FX_INVALID_EFFECT);
}
} // namespace lab
