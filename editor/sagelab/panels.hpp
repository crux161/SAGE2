// SPDX-License-Identifier: MPL-2.0
// SAGE·Lab panels. Each panel renders editor-side views and reports user
// intent through callbacks; the window owns all engine access.
#pragma once
#include "model.hpp"
#include "widgets.hpp"
#include <QDateTime>
#include <QWidget>
#include <functional>
#include <vector>

class QCheckBox;
class QComboBox;
class QLineEdit;
class QListWidget;
class QPushButton;
class QSlider;
class QStackedWidget;
class QTextEdit;
class QTreeWidget;
class QTreeWidgetItem;

namespace lab {
// ------------------------------------------------------------------ Outliner
class Outliner final : public QWidget {
public:
    explicit Outliner(QWidget* parent = nullptr);
    void setEntities(const std::vector<EntityView>& entities, Sage2Entity selected);
    void select(Sage2Entity entity);
    void beginRename();
    int entityCount() const;
    std::function<void(Sage2Entity)> selected;
    std::function<void(Sage2Entity, QString)> renamed;
    std::function<void()> addEmpty, addRenderable, duplicate, remove;
private:
    void filter(const QString& text);
    QTreeWidget* tree_{};
    QTreeWidgetItem* root_{};
    QLabel* footer_{};
    bool syncing_{};
};

// ----------------------------------------------------------------- Inspector
class Inspector final : public QWidget {
public:
    explicit Inspector(QWidget* parent = nullptr);
    void showEntity(const EntityView& entity, const std::vector<AssetView>& assets);
    void updateTransform(const Sage2Transform& transform); // external change (undo, nudge)
    void showAsset(const AssetView& asset, const QStringList& users);
    void clear();
    QDoubleSpinBox* positionField(int axis) const;
    std::function<void(Sage2Entity, Sage2Transform)> transformEdited; // live, while editing
    std::function<void()> transformCommitted;                          // gesture finished
    std::function<void(Sage2Entity, Sage2Transform)> transformReset;
    std::function<void(Sage2Entity, QString)> renamed;
    std::function<void(Sage2Entity, Sage2Renderable)> renderableChanged;
private:
    Sage2Transform current() const;
    QStackedWidget* pages_{};
    // Entity page
    Sage2Entity entity_{};
    mutable Sage2Quat lastRotation_{};
    QLineEdit* name_{};
    QLabel* entityId_{};
    QLabel* entityKind_{};
    Vec3Editor* position_{};
    Vec3Editor* rotation_{};
    Vec3Editor* scale_{};
    Section* renderSection_{};
    QComboBox* mesh_{};
    QComboBox* material_{};
    QPushButton* addRenderable_{};
    std::vector<AssetView> assets_;
    bool syncing_{};
    // Asset page
    QLabel* assetPreview_{};
    QLabel* assetName_{};
    QLabel* assetType_{};
    QLabel* assetGuid_{};
    QLabel* assetHandle_{};
    QLabel* assetSize_{};
    QLabel* assetUsers_{};
};

// ------------------------------------------------------------ ContentBrowser
class ContentBrowser final : public QWidget {
public:
    explicit ContentBrowser(QWidget* parent = nullptr);
    void setAssets(const std::vector<AssetView>& assets);
    int assetCount() const { return static_cast<int>(assets_.size()); }
    std::function<void(Sage2AssetGuid)> selected;
private:
    void rebuild();
    QListWidget* list_{};
    QLineEdit* search_{};
    QLabel* count_{};
    Segmented* filter_{};
    Segmented* mode_{};
    std::vector<AssetView> assets_;
};

// ----------------------------------------------------------- MaterialLibrary
class MaterialLibrary final : public QWidget {
public:
    explicit MaterialLibrary(QWidget* parent = nullptr);
    void setAssets(const std::vector<AssetView>& assets);
    std::function<void(Sage2AssetGuid)> selected;
protected:
    void resizeEvent(QResizeEvent*) override;
private:
    void fit();
    struct Group { QLabel* caption; QListWidget* list; Sage2AssetType type; QString title; };
    std::vector<Group> groups_;
    QLineEdit* search_{};
};

// ------------------------------------------------------------------- Console
class Console final : public QWidget {
public:
    explicit Console(QWidget* parent = nullptr);
    void append(Sage2LogLevel level, const QString& text);
    int entryCount() const { return static_cast<int>(entries_.size()); }
private:
    struct Entry { QDateTime time; Sage2LogLevel level; QString text; };
    bool visible(const Entry& e) const;
    void appendHtml(const Entry& e);
    void rebuild();
    void updateCounts();
    std::vector<Entry> entries_;
    QTextEdit* view_{};
    QLineEdit* search_{};
    std::array<QToolButton*, 3> levels_{};
    QCheckBox* autoScroll_{};
};

// -------------------------------------------------------------- RendererPanel
class RendererPanel final : public QWidget {
public:
    explicit RendererPanel(QWidget* parent = nullptr);
    void refresh(const Sage2GraphicsInfo& info, QSize extent, double fps, std::uint32_t draws);
private:
    QLabel* row(Section* section, const QString& name);
    QLabel* feature(Section* section, const QString& name);
    QLabel *device_{}, *api_{}, *vendor_{}, *driver_{};
    QLabel *dynamic_{}, *sync2_{}, *runtimeArray_{}, *partial_{}, *nonuniform_{}, *portability_{};
    QLabel *frames_{}, *draws_{}, *rebuilds_{}, *attaches_{}, *vma_{}, *extent_{}, *fps_{};
    QLabel *validation_{}, *errors_{}, *warnings_{};
};

// -------------------------------------------------------------------- Sculpt
struct BrushState {
    QString brush{"Standard"};
    int size{64};
    int focalShift{0};
    int intensity{25};
    bool subtract{};
    std::array<bool, 3> symmetry{true, false, false};
    bool dynamic{true};
    bool lazyMouse{};
};

class SculptShelf final : public QWidget {
public:
    explicit SculptShelf(QWidget* parent = nullptr);
    const BrushState& state() const { return state_; }
    std::function<void(const BrushState&)> changed;
private:
    void emitChanged();
    BrushState state_;
    QLabel* currentPreview_{};
    QLabel* currentName_{};
};

class SculptTools final : public QWidget {
public:
    explicit SculptTools(QWidget* parent = nullptr);
    std::function<void(const QString&)> action;
};

QPixmap brushPreview(int index, int size, qreal dpr);
} // namespace lab
