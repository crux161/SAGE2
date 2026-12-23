// SPDX-License-Identifier: MPL-2.0
// ReShade FX authoring: loaded effects, technique order and the parameters each
// effect declares. Reports intent only; the window owns the engine.
#pragma once
#include "widgets.hpp"
#include <sage2/sage2_fx_abi.h>
#include <QWidget>
#include <functional>
#include <vector>

class QCheckBox;
class QLabel;
class QPlainTextEdit;
class QTreeWidget;
class QVBoxLayout;

namespace lab {
struct FxUniform { Sage2FxUniformInfo info{}; Sage2FxValue value{}; };
struct FxEffect { Sage2FxEffectInfo info{}; QString log; };

class FxPanel final : public QWidget {
public:
    explicit FxPanel(QWidget* parent = nullptr);
    void setAvailable(bool available); // false: this build has no effect compiler
    void setEnabledAll(bool on);
    void setEffects(std::vector<FxEffect> effects);
    void setTechniques(std::vector<Sage2FxTechniqueInfo> techniques); // rebuilds only when the list itself changed
    void setUniforms(Sage2FxEffect effect, const QString& title, std::vector<FxUniform> uniforms);
    void setStats(const Sage2FxStats& stats);
    void setMessage(const QString& text, bool error);
    Sage2FxEffect currentEffect() const;
    void select(Sage2FxEffect effect);

    std::function<void(bool)> toggledAll;
    std::function<void()> addFile, savePreset, loadPreset, reloadAll;
    std::function<void(Sage2FxEffect)> unload, selected;
    std::function<void(Sage2FxEffect, const QString&, bool)> techniqueToggled;
    std::function<void(Sage2FxEffect, const QString&, int)> techniqueMoved;
    std::function<void(Sage2FxEffect, std::uint32_t, std::uint32_t, Sage2FxValue, std::uint32_t)> uniformChanged; // index, first, value, count
    std::function<void(Sage2FxEffect, std::uint32_t)> uniformReset;
private:
    QWidget* field(std::uint32_t index, const FxUniform& u);
    void move(int by);
    void syncButtons();
    QCheckBox* all_{};
    QTreeWidget* list_{};
    QToolButton *up_{}, *down_{}, *remove_{};
    std::vector<QWidget*> live_;
    QLabel *message_{}, *stats_{}, *empty_{};
    QPlainTextEdit* log_{};
    Section* parameters_{};
    QWidget* fields_{};
    QVBoxLayout* fieldHost_{};
    std::vector<FxEffect> effects_;
    std::vector<Sage2FxTechniqueInfo> techniques_;
    Sage2FxEffect shown_{};
    bool syncing_{}, available_{true};
};
} // namespace lab
