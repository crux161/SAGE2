// SPDX-License-Identifier: MPL-2.0
#include "widgets.hpp"
#include "theme.hpp"
#include <QApplication>
#include <QButtonGroup>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QSlider>
#include <QStackedWidget>
#include <QTabBar>
#include <QToolButton>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>

namespace lab {
QToolButton* toolButton(Glyph glyph, const QString& tip, std::function<void()> onClick, QWidget* parent) {
    auto button = new QToolButton(parent);
    button->setIcon(icon(glyph));
    button->setIconSize({16, 16});
    button->setToolTip(tip);
    button->setAutoRaise(true);
    button->setCursor(Qt::PointingHandCursor);
    if (onClick) QObject::connect(button, &QToolButton::clicked, button, [fn = std::move(onClick)] { fn(); });
    return button;
}

QLabel* label(const QString& text, const char* objectName, QWidget* parent) {
    auto l = new QLabel(text, parent);
    if (objectName) l->setObjectName(objectName);
    return l;
}

void quietWheel(QWidget* field) {
    struct Filter final : QObject {
        using QObject::QObject;
        bool eventFilter(QObject* watched, QEvent* event) override {
            if (event->type() != QEvent::Wheel || static_cast<QWidget*>(watched)->hasFocus()) return false;
            event->ignore(); // the parent scroll area takes it
            return true;
        }
    };
    field->setFocusPolicy(Qt::StrongFocus);
    field->installEventFilter(new Filter(field));
}

QWidget* hline(QWidget* parent) {
    auto line = new QWidget(parent);
    line->setFixedHeight(1);
    line->setStyleSheet("background:#2b2d33;");
    return line;
}

// ---------------------------------------------------------------- PanelDock
PanelDock::PanelDock(const QString& objectName, QWidget* parent) : QDockWidget(parent) {
    setObjectName(objectName);
    setWindowTitle(objectName);
    setFeatures(DockWidgetMovable | DockWidgetFloatable | DockWidgetClosable);

    auto header = new QWidget;
    header->setObjectName("panelHeader");
    header->setAttribute(Qt::WA_StyledBackground);
    auto row = new QHBoxLayout(header);
    row->setContentsMargins(4, 0, 4, 0);
    row->setSpacing(2);
    tabs_ = new QButtonGroup(this);
    tabs_->setExclusive(true);
    tabRow_ = new QHBoxLayout;
    tabRow_->setSpacing(0);
    row->addLayout(tabRow_);
    row->addStretch(1);
    actionHost_ = new QHBoxLayout;
    actionHost_->setSpacing(1);
    row->addLayout(actionHost_);
    auto more = new QToolButton;
    more->setObjectName("flat");
    more->setAutoRaise(true);
    more->setIcon(icon(Glyph::More));
    more->setToolTip("Panel options");
    more->setPopupMode(QToolButton::InstantPopup);
    auto menu = new QMenu(more);
    menu->addAction(icon(Glyph::Float), "Float panel", this, [this] { setFloating(!isFloating()); });
    menu->addAction(icon(Glyph::Close), "Close panel", this, [this] { close(); });
    more->setMenu(menu);
    more->setStyleSheet("QToolButton::menu-indicator { image:none; }");
    row->addWidget(more);
    setTitleBarWidget(header);

    stack_ = new QStackedWidget;
    stack_->setObjectName("panelBody");
    setWidget(stack_);
    QObject::connect(tabs_, &QButtonGroup::idClicked, this, [this](int index) { setCurrent(index); });
}

int PanelDock::addPage(const QString& title, QWidget* page, std::vector<QToolButton*> actions) {
    const int index = static_cast<int>(tabs_->buttons().size());
    auto tab = new QToolButton;
    tab->setObjectName("panelTab");
    tab->setText(title);
    tab->setCheckable(true);
    tab->setChecked(index == 0);
    tab->setCursor(Qt::PointingHandCursor);
    tab->setFocusPolicy(Qt::NoFocus);
    tabs_->addButton(tab, index);
    tabRow_->addWidget(tab);
    stack_->addWidget(page);
    for (auto a : actions) { actionHost_->addWidget(a); a->setVisible(index == current()); }
    actions_.push_back(std::move(actions));
    if (index == 0) setWindowTitle(title);
    return index;
}

void PanelDock::setCurrent(int index) {
    if (auto b = tabs_->button(index)) b->setChecked(true);
    stack_->setCurrentIndex(index);
    for (std::size_t page = 0; page < actions_.size(); ++page)
        for (auto a : actions_[page]) a->setVisible(static_cast<int>(page) == index);
    if (auto b = tabs_->button(index)) setWindowTitle(b->text());
}

int PanelDock::current() const { return std::max(0, tabs_->checkedId()); }

// ---------------------------------------------------------------- Segmented
Segmented::Segmented(QWidget* parent) : QWidget(parent) {
    setObjectName("segmented");
    setAttribute(Qt::WA_StyledBackground);
    layout_ = new QHBoxLayout(this);
    layout_->setContentsMargins(2, 2, 2, 2);
    layout_->setSpacing(2);
    group_ = new QButtonGroup(this);
    group_->setExclusive(true);
    // idToggled also covers keyboard and accessibility activation, not just clicks.
    QObject::connect(group_, &QButtonGroup::idToggled, this, [this](int id, bool on) { if (on && changed) changed(id); });
}

QToolButton* Segmented::add(const QString& text, Glyph glyph, const QString& tip) {
    auto b = new QToolButton;
    b->setText(text);
    b->setIcon(icon(glyph));
    b->setIconSize({14, 14});
    b->setToolButtonStyle(text.isEmpty() ? Qt::ToolButtonIconOnly : Qt::ToolButtonTextBesideIcon);
    b->setCheckable(true);
    b->setToolTip(tip.isEmpty() ? text : tip);
    b->setCursor(Qt::PointingHandCursor);
    const int id = static_cast<int>(group_->buttons().size());
    group_->addButton(b, id);
    layout_->addWidget(b);
    if (id == 0) b->setChecked(true);
    return b;
}

QToolButton* Segmented::addIconOnly(Glyph glyph, const QString& tip) { return add({}, glyph, tip); }

void Segmented::setCurrent(int index) {
    if (auto b = group_->button(index)) b->setChecked(true);
}

int Segmented::current() const { return group_->checkedId(); }

// ------------------------------------------------------------------ Section
Section::Section(const QString& title, Glyph glyph, const QColor& tint, QWidget* parent) : QWidget(parent) {
    auto outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);

    auto header = new QWidget;
    header->setObjectName("sectionHeader");
    header->setAttribute(Qt::WA_StyledBackground);
    headerLayout_ = new QHBoxLayout(header);
    headerLayout_->setContentsMargins(6, 0, 6, 0);
    headerLayout_->setSpacing(2);
    toggle_ = new QToolButton;
    toggle_->setObjectName("sectionToggle");
    toggle_->setText(title);
    toggle_->setIcon(icon(glyph, tint));
    toggle_->setIconSize({14, 14});
    toggle_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    toggle_->setCheckable(true);
    toggle_->setChecked(true);
    toggle_->setCursor(Qt::PointingHandCursor);
    toggle_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    auto chevron = new QLabel;
    chevron->setFixedWidth(10);
    chevron->setText("▾");
    chevron->setStyleSheet("color:#7c818c;");
    headerLayout_->addWidget(chevron);
    headerLayout_->addWidget(toggle_, 1);
    outer->addWidget(header);

    bodyWidget_ = new QWidget;
    bodyWidget_->setObjectName("sectionBody");
    bodyWidget_->setAttribute(Qt::WA_StyledBackground);
    bodyLayout_ = new QVBoxLayout(bodyWidget_);
    bodyLayout_->setContentsMargins(12, 8, 10, 10);
    bodyLayout_->setSpacing(6);
    grid_ = new QGridLayout;
    grid_->setHorizontalSpacing(10);
    grid_->setVerticalSpacing(5);
    grid_->setColumnMinimumWidth(0, 64);
    grid_->setColumnStretch(1, 1);
    bodyLayout_->addLayout(grid_);
    outer->addWidget(bodyWidget_);
    QObject::connect(toggle_, &QToolButton::toggled, this, [this, chevron](bool on) {
        bodyWidget_->setVisible(on);
        chevron->setText(on ? "▾" : "▸");
    });
}

void Section::addHeaderAction(QToolButton* button) { headerLayout_->addWidget(button); }

void Section::addRow(const QString& name, QWidget* field) {
    auto l = label(name, "propLabel");
    grid_->addWidget(l, rows_, 0, Qt::AlignVCenter);
    grid_->addWidget(field, rows_, 1);
    ++rows_;
}

void Section::setExpanded(bool expanded) { toggle_->setChecked(expanded); }

// ---------------------------------------------------------------- AxisField
AxisField::AxisField(const QString& axis, const QColor& color, QWidget* parent) : QWidget(parent) {
    auto row = new QHBoxLayout(this);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(0);
    tab_ = new QLabel(axis);
    tab_->setAlignment(Qt::AlignCenter);
    tab_->setFixedWidth(16);
    tab_->setCursor(Qt::SizeHorCursor);
    tab_->setToolTip("Drag to scrub · Shift fine · Ctrl coarse");
    tab_->setStyleSheet(QString("background:%1; color:#101114; font-weight:700; font-size:10px;"
                                "border-top-left-radius:4px; border-bottom-left-radius:4px;").arg(color.name()));
    spin_ = new QDoubleSpinBox;
    spin_->setButtonSymbols(QAbstractSpinBox::NoButtons);
    spin_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    spin_->setRange(-999999999, 999999999);
    spin_->setStyleSheet("QDoubleSpinBox { border-top-left-radius:0; border-bottom-left-radius:0; border-left:0; }");
    spin_->setMinimumWidth(48);
    row->addWidget(tab_);
    row->addWidget(spin_, 1);
    tab_->installEventFilter(this);
    QObject::connect(spin_, &QDoubleSpinBox::editingFinished, this, [this] { if (ended) ended(); });
}

bool AxisField::eventFilter(QObject* watched, QEvent* event) {
    if (watched != tab_) return false;
    switch (event->type()) {
    case QEvent::MouseButtonPress: {
        auto e = static_cast<QMouseEvent*>(event);
        if (e->button() != Qt::LeftButton) return false;
        pressPos_ = e->globalPosition();
        pressValue_ = spin_->value();
        dragging_ = true;
        if (began) began();
        return true;
    }
    case QEvent::MouseMove: {
        if (!dragging_) return false;
        auto e = static_cast<QMouseEvent*>(event);
        double speed = spin_->singleStep() * 0.25;
        if (e->modifiers() & Qt::ShiftModifier) speed *= 0.1;
        if (e->modifiers() & Qt::ControlModifier) speed *= 10;
        spin_->setValue(pressValue_ + (e->globalPosition().x() - pressPos_.x()) * speed);
        return true;
    }
    case QEvent::MouseButtonRelease:
        if (!dragging_) return false;
        dragging_ = false;
        if (ended) ended();
        return true;
    case QEvent::MouseButtonDblClick:
        spin_->setFocus();
        spin_->selectAll();
        return true;
    default:
        return false;
    }
}

// --------------------------------------------------------------- Vec3Editor
Vec3Editor::Vec3Editor(double step, int decimals, QWidget* parent) : QWidget(parent) {
    auto row = new QHBoxLayout(this);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(4);
    const QColor colors[] = {theme::axisX, theme::axisY, theme::axisZ};
    const char* names[] = {"X", "Y", "Z"};
    for (int i = 0; i < 3; ++i) {
        auto f = new AxisField(names[i], colors[i]);
        f->spin()->setSingleStep(step);
        f->spin()->setDecimals(decimals);
        QObject::connect(f->spin(), &QDoubleSpinBox::valueChanged, this, [this] { if (!syncing_ && changed) changed(); });
        f->ended = [this] { if (!syncing_ && committed) committed(); };
        fields_[static_cast<std::size_t>(i)] = f;
        row->addWidget(f, 1);
    }
}

std::array<double, 3> Vec3Editor::value() const {
    // A field shows a few decimals; an axis nobody touched keeps every digit it was given.
    std::array<double, 3> v{};
    for (std::size_t i = 0; i < 3; ++i) { const double seen = fields_[i]->spin()->value(); v[i] = seen == shown_[i] ? exact_[i] : seen; }
    return v;
}

void Vec3Editor::setValue(const std::array<double, 3>& v) {
    syncing_ = true;
    for (std::size_t i = 0; i < 3; ++i) {
        if (!fields_[i]->spin()->hasFocus() || value()[i] != v[i]) fields_[i]->spin()->setValue(v[i]);
        exact_[i] = v[i];
        shown_[i] = fields_[i]->spin()->value();
    }
    syncing_ = false;
}

// -------------------------------------------------------------- SliderField
SliderField::SliderField(double min, double max, double step, int decimals, const QString& suffix, bool deferred, QWidget* parent)
    : QWidget(parent), deferred_{deferred} {
    auto row = new QHBoxLayout(this);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(8);
    slider_ = new QSlider(Qt::Horizontal);
    slider_->setMinimumWidth(48);
    spin_ = new QDoubleSpinBox;
    spin_->setButtonSymbols(QAbstractSpinBox::NoButtons);
    spin_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    spin_->setKeyboardTracking(false);
    spin_->setFixedWidth(78);
    quietWheel(slider_);
    quietWheel(spin_);
    row->addWidget(slider_, 1);
    row->addWidget(spin_);
    setSpec(min, max, step, decimals, suffix);
    QObject::connect(slider_, &QSlider::valueChanged, this, [this](int ticks) {
        if (syncing_) return;
        syncing_ = true;
        spin_->setValue(spin_->minimum() + ticks * step_);
        syncing_ = false;
        if (changed && !(deferred_ && slider_->isSliderDown())) changed(spin_->value());
    });
    QObject::connect(slider_, &QSlider::sliderReleased, this, [this] { if (deferred_ && changed) changed(spin_->value()); });
    QObject::connect(spin_, &QDoubleSpinBox::valueChanged, this, [this](double v) {
        if (syncing_) return;
        setValue(v);
        if (changed) changed(v);
    });
}

void SliderField::setSpec(double min, double max, double step, int decimals, const QString& suffix) {
    syncing_ = true;
    step_ = step;
    spin_->setDecimals(decimals);
    spin_->setRange(min, max);
    spin_->setSingleStep(step);
    spin_->setSuffix(suffix);
    slider_->setRange(0, static_cast<int>(std::lround((max - min) / step)));
    slider_->setValue(static_cast<int>(std::lround((spin_->value() - min) / step)));
    syncing_ = false;
}

void SliderField::setValue(double v) {
    syncing_ = true;
    spin_->setValue(v);
    slider_->setValue(static_cast<int>(std::lround((v - spin_->minimum()) / step_)));
    syncing_ = false;
}

// --------------------------------------------------------------- StatusPill
StatusPill::StatusPill(QWidget* parent) : QWidget(parent) {}

void StatusPill::set(const QColor& color, const QString& text) {
    if (color == color_ && text == text_) return;
    color_ = color;
    text_ = text;
    updateGeometry();
    update();
}

QSize StatusPill::sizeHint() const {
    return {fontMetrics().horizontalAdvance(text_) + 30, 20};
}

void StatusPill::paintEvent(QPaintEvent*) {
    if (text_.isEmpty()) return; // nothing measured yet
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    QColor bg = color_;
    bg.setAlpha(36);
    p.setBrush(bg);
    const QRectF r = QRectF(rect()).adjusted(2, 2, -2, -2);
    p.drawRoundedRect(r, r.height() / 2, r.height() / 2);
    p.setBrush(color_);
    p.drawEllipse(QPointF(r.left() + 9, r.center().y()), 3, 3);
    p.setPen(theme::text);
    p.drawText(r.adjusted(17, 0, -6, 0), Qt::AlignVCenter | Qt::AlignLeft, text_);
}
} // namespace lab
