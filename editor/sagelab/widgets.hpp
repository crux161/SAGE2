// SPDX-License-Identifier: MPL-2.0
// Reusable SAGE·Lab building blocks. None of these use Q_OBJECT: callbacks are
// plain std::function members so the editor needs no moc step.
#pragma once
#include "icons.hpp"
#include <QDockWidget>
#include <QDoubleSpinBox>
#include <QWidget>
#include <array>
#include <functional>
#include <vector>

class QButtonGroup;
class QHBoxLayout;
class QGridLayout;
class QLabel;
class QSlider;
class QStackedWidget;
class QTabBar;
class QToolButton;
class QVBoxLayout;

namespace lab {
QToolButton* toolButton(Glyph glyph, const QString& tip, std::function<void()> onClick = {}, QWidget* parent = nullptr);
QLabel* label(const QString& text, const char* objectName = nullptr, QWidget* parent = nullptr);
// Lets the wheel scroll the panel unless the field has been clicked into.
void quietWheel(QWidget* field);
QWidget* hline(QWidget* parent = nullptr);

// A dock whose title bar is a tab strip (one tab per page) with per-page
// header actions on the right. Dragging empty header space moves the dock.
class PanelDock final : public QDockWidget {
public:
    PanelDock(const QString& objectName, QWidget* parent);
    int addPage(const QString& title, QWidget* page, std::vector<QToolButton*> actions = {});
    void setCurrent(int index);
    int current() const;
private:
    QButtonGroup* tabs_{};
    QHBoxLayout* tabRow_{};
    QStackedWidget* stack_{};
    QHBoxLayout* actionHost_{};
    std::vector<std::vector<QToolButton*>> actions_;
};

// Exclusive button group drawn as a pill-shaped segmented control.
class Segmented final : public QWidget {
public:
    explicit Segmented(QWidget* parent = nullptr);
    QToolButton* add(const QString& text, Glyph glyph, const QString& tip = {});
    QToolButton* addIconOnly(Glyph glyph, const QString& tip);
    void setCurrent(int index);
    int current() const;
    std::function<void(int)> changed;
private:
    QButtonGroup* group_{};
    QHBoxLayout* layout_{};
};

// Collapsible inspector card with a bold header and optional header actions.
class Section final : public QWidget {
public:
    Section(const QString& title, Glyph glyph, const QColor& tint, QWidget* parent = nullptr);
    QGridLayout* grid() const { return grid_; }
    QVBoxLayout* body() const { return bodyLayout_; }
    void addHeaderAction(QToolButton* button);
    void addRow(const QString& name, QWidget* field);
    void setExpanded(bool expanded);
private:
    QToolButton* toggle_{};
    QWidget* bodyWidget_{};
    QVBoxLayout* bodyLayout_{};
    QGridLayout* grid_{};
    QHBoxLayout* headerLayout_{};
    int rows_{};
};

// A numeric field with a coloured axis tab. Dragging the tab scrubs the value
// (Shift = fine, Ctrl/Cmd = coarse); the gesture is reported via began/ended so
// one drag becomes one undo step.
class AxisField final : public QWidget {
public:
    AxisField(const QString& axis, const QColor& color, QWidget* parent = nullptr);
    QDoubleSpinBox* spin() const { return spin_; }
    std::function<void()> began;
    std::function<void()> ended;
protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
private:
    QLabel* tab_{};
    QDoubleSpinBox* spin_{};
    QPointF pressPos_{};
    double pressValue_{};
    bool dragging_{};
};

class Vec3Editor final : public QWidget {
public:
    explicit Vec3Editor(double step, int decimals, QWidget* parent = nullptr);
    std::array<double, 3> value() const;
    void setValue(const std::array<double, 3>& v);  // never emits changed
    QDoubleSpinBox* field(int axis) const { return fields_[static_cast<std::size_t>(axis)]->spin(); }
    std::function<void()> changed;  // user edit (typing, stepping or scrubbing)
    std::function<void()> committed; // edit gesture finished
private:
    std::array<AxisField*, 3> fields_{};
    std::array<double, 3> exact_{}, shown_{}; // last value set, and how the field rounded it
    bool syncing_{};
};

// Slider with a numeric field. A deferred field reports only finished gestures,
// for values that are expensive to apply (reallocations).
class SliderField final : public QWidget {
public:
    SliderField(double min, double max, double step, int decimals, const QString& suffix, bool deferred = false, QWidget* parent = nullptr);
    double value() const { return spin_->value(); }
    void setValue(double v);  // never emits changed
    void setSpec(double min, double max, double step, int decimals, const QString& suffix);
    QDoubleSpinBox* spin() const { return spin_; }
    std::function<void(double)> changed;
private:
    QSlider* slider_{};
    QDoubleSpinBox* spin_{};
    double step_{1};
    bool deferred_{}, syncing_{};
};

// Small coloured dot + text, used for status and validation indicators.
class StatusPill final : public QWidget {
public:
    explicit StatusPill(QWidget* parent = nullptr);
    void set(const QColor& color, const QString& text);
protected:
    void paintEvent(QPaintEvent*) override;
    QSize sizeHint() const override;
private:
    QColor color_;
    QString text_;
};
} // namespace lab
