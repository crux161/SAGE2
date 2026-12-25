// SPDX-License-Identifier: MPL-2.0
// SAGE·Lab panels. Each panel renders editor-side views and reports user
// intent through callbacks; the window owns all engine access.
#pragma once
#include "model.hpp"
#include "widgets.hpp"
#include <sage2/sage2_atmosphere_abi.h>
#include <sage2/sage2_gameplay_abi.h>
#include <sage2/sage2_telemetry_abi.h>
#include <sage2/sage2_visbuf_abi.h>
#include <sage2/sage2_lighting_abi.h>
#include <QDateTime>
#include <QWidget>
#include <functional>
#include <vector>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLineEdit;
class QListWidget;
class QPushButton;
class QSlider;
class QSpinBox;
class QStackedWidget;
class QTextEdit;
class QTreeWidget;
class QTreeWidgetItem;
class QVBoxLayout;

namespace lab {
// ------------------------------------------------------------------ Outliner
class Outliner final : public QWidget {
public:
    explicit Outliner(QWidget* parent = nullptr);
    void setEntities(const std::vector<EntityView>& entities, Sage2Entity selected);
    void setTitle(const QString& title);
    QString title() const;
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
    void showEntity(const EntityView& entity, const std::vector<AssetView>& assets,
                    const Sage2MaterialParams* material = nullptr);
    void updateTransform(const Pose& transform); // external change (undo, nudge)
    void showAsset(const AssetView& asset, const QStringList& users);
    void clear();
    QDoubleSpinBox* positionField(int axis) const;
    std::function<void(Sage2Entity, Pose)> transformEdited; // live, while editing
    std::function<void()> transformCommitted;                          // gesture finished
    std::function<void(Sage2Entity, Pose)> transformReset;
    std::function<void(Sage2Entity, QString)> renamed;
    std::function<void(Sage2Entity, Sage2Renderable)> renderableChanged;
    std::function<void(Sage2AssetHandle, Sage2MaterialParams)> materialEdited;
private:
    Pose current() const;
    Sage2MaterialParams currentMaterial() const;
    QStackedWidget* pages_{};
    // Entity page
    Sage2Entity entity_{};
    Sage2AssetHandle materialHandle_{};
    mutable Sage2Quat lastRotation_{};
    QLineEdit* name_{};
    QLabel* entityId_{};
    QLabel* entityKind_{};
    QTextEdit* sourceMetadata_{};
    Vec3Editor* position_{};
    Vec3Editor* rotation_{};
    Vec3Editor* scale_{};
    Section* renderSection_{};
    QComboBox* mesh_{};
    QComboBox* material_{};
    Section* pbrSection_{};
    QComboBox* matType_{};
    Vec3Editor* baseColor_{};
    QDoubleSpinBox* metallic_{};
    QDoubleSpinBox* roughness_{};
    QDoubleSpinBox* ior_{};
    Vec3Editor* absorptionColor_{};
    QDoubleSpinBox* absorptionStrength_{};
    Vec3Editor* emissionColor_{};
    QDoubleSpinBox* emissionStrength_{};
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

// ------------------------------------------------------- RenderSettingsPanel
// Laura-inspired path-tracing & look-dev controls (all via C11 Look-Dev ABI).
class RenderSettingsPanel final : public QWidget {
public:
    explicit RenderSettingsPanel(QWidget* parent = nullptr);
    void setSettings(const Sage2RenderSettings& s);
    void setPostSettings(const Sage2PostSettings& p);
    void setAtmosphereSettings(const Sage2AtmosphereSettings& a);
    void setHudEnabled(bool enabled);
    void refreshStats(const Sage2LookDevStats& stats);
    void setVisBufDebugMode(std::uint32_t mode);
    void refreshVisBufStats(const Sage2VisBufStats& stats);
    void setLightingSettings(const Sage2LightingSettings& s);
    void refreshLightingStats(const Sage2LightingCaps& caps, const Sage2LightingStats& stats);
    std::function<void(const Sage2RenderSettings&)> settingsChanged;
    std::function<void(const Sage2PostSettings&)> postSettingsChanged;
    std::function<void(const Sage2AtmosphereSettings&)> atmosphereChanged;
    std::function<void(bool)> hudToggled;
    std::function<void()> resetAccumulation;
    std::function<void()> loadShowcase;
    std::function<void()> loadCourtyardM6;
    std::function<void()> loadFirelitCourtyardM7;
    std::function<void(std::uint32_t)> visBufDebugChanged;
    std::function<void(const Sage2LightingSettings&)> lightingSettingsChanged;
    std::function<void(bool)> lightingRtToggled;
    std::function<void()> importGltf;
    std::function<void()> loadSkybox;
    std::function<void()> reloadShaders;
    std::function<void()> spawnSplineTrack;
    std::function<void()> spawnSplineTube;
private:
    void emitSettings();
    void emitPostSettings();
    void emitAtmosphereSettings();
    void emitLightingSettings();
    QLabel* statRow(Section* section, const QString& name);
    QComboBox* renderMode_{};
    QComboBox* debugMode_{};
    QComboBox* tonemap_{};
    QSpinBox* raysPerPixel_{};
    QSpinBox* bouncesPerRay_{};
    QCheckBox* accumulate_{};
    QSpinBox* aabbCutoff_{};
    QSpinBox* triCutoff_{};
    QDoubleSpinBox* exposure_{};
    QDoubleSpinBox* skyIntensity_{};
    QSlider* renderScale_{};
    QLabel* renderScaleLabel_{};
    QCheckBox* denoise_{};
    QCheckBox* autoExposure_{};
    QCheckBox* fogEnabled_{};
    QDoubleSpinBox* fogDensity_{};
    QDoubleSpinBox* fogFalloff_{};
    QDoubleSpinBox* bloomIntensity_{};
    QDoubleSpinBox* bloomThreshold_{};
    // M4 Physical Atmosphere & GPU HUD controls
    QCheckBox* physicalSky_{};
    QCheckBox* ditherEnabled_{};
    QCheckBox* hudEnabled_{};
    QDoubleSpinBox* sunElevation_{};
    QDoubleSpinBox* sunAzimuth_{};
    QDoubleSpinBox* sunIntensity_{};
    QDoubleSpinBox* mieAnisotropy_{};
    QDoubleSpinBox* aerialStrength_{};
    QLabel *samples_{}, *tris_{}, *bvhNodes_{}, *instances_{}, *skybox_{}, *reloads_{}, *renderExtent_{};
    // M6 Visibility Buffer & Virtualized Geometry controls (strictly via C11 Sage2VisBufApi)
    QComboBox* visBufDebug_{};
    QLabel *vbVirtualTris_{}, *vbPages_{}, *vbEvicted_{}, *vbRasterSplit_{};
    // M7 Toggleable Hybrid Lighting, Shadows, Temporal Pipeline & RT GI (strictly via C11 Sage2LightingApi)
    QCheckBox* rtToggle_{};
    QComboBox* lightingDebug_{};
    QDoubleSpinBox* rainWetness_{};
    QDoubleSpinBox* fireIntensity_{};
    QCheckBox* acescgToggle_{};
    QLabel *ltBackend_{}, *ltModeSwitches_{}, *ltLightsProbes_{}, *ltPassTimings_{};
    Sage2LightingSettings lastLighting_{};
    bool syncing_{};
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

// ------------------------------------------------------------ TelemetryPanel
// M5 Correlated CPU/GPU/RenderGraph/VMA/JobSystem telemetry dock (strictly via C11 ABI).
class TelemetryPanel final : public QWidget {
public:
    explicit TelemetryPanel(QWidget* parent = nullptr);
    void refresh(const Sage2FramePacingStats& pacing,
                 const Sage2RenderGraphStats& graph,
                 const Sage2MemoryStats& memory,
                 const Sage2QueueCaps& queues,
                 const Sage2JobStats& jobs,
                 const std::vector<Sage2GpuPassTiming>& passes);
    int passRowCount() const noexcept { return passRows_; }
    std::function<void()> exportGraphJson;
    std::function<void()> exportTraceJson;
    std::function<void()> resetPacing;
private:
    QLabel* row(Section* section, const QString& name);
    QLabel *cpuPacing_{}, *gpuPacing_{}, *hitches_{}, *traceRing_{};
    QLabel *rgPasses_{}, *rgBarriers_{}, *rgAliasing_{}, *rgCompile_{};
    QLabel *vmaResidency_{}, *stagingRing_{}, *pipeCache_{}, *deferredQ_{};
    QLabel *queueCaps_{}, *faultCap_{}, *jobWorkers_{}, *jobCounters_{};
    QTreeWidget* passTree_{};
    int passRows_{0};
};

// ------------------------------------------------------------- GameplayPanel
// M2 Roslyn-generated Script Inspector + PIE / Hot-Reload / Asset DB controls.
struct ScriptPropertyView {
    Sage2PropertyDesc desc{};
    float value{};
};
struct ScriptTypeView {
    Sage2ScriptTypeDesc desc{};
    std::vector<ScriptPropertyView> props;
};

class GameplayPanel final : public QWidget {
public:
    explicit GameplayPanel(QWidget* parent = nullptr);
    void setPlaying(bool playing, int revision);
    void setScripts(const std::vector<ScriptTypeView>& scripts);
    void setAssetDbSummary(const QString& summary);
    std::function<void()> playToggled;
    std::function<void()> hotReload;
    std::function<void()> loadGlassDragon;
    std::function<void()> saveScene;
    std::function<void()> openScene;
    std::function<void()> cookManifest;
    std::function<void(std::uint32_t typeId, std::uint32_t propIndex, float value)> propertyEdited;
private:
    QPushButton* playBtn_{};
    QPushButton* reloadBtn_{};
    QLabel* stateLabel_{};
    QLabel* dbLabel_{};
    QWidget* propsHost_{};
    QVBoxLayout* propsLayout_{};
    bool syncing_{};
};
} // namespace lab
