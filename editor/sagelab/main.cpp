// SPDX-License-Identifier: MPL-2.0
// SAGE·Lab main window. The editor reaches the engine only through the C11
// engine/graphics ABI; panels see copied editor-side views (model.hpp).
#include "../../runtime/common/mac_restore.hpp"
#include "../../runtime/common/window_support.hpp"
#include "../../runtime/common/fixed_step.hpp"
#include "../assetdb/asset_db.hpp"
#ifdef SAGE2_WITH_SCRIPTING
#include "../../runtime/player/script_host.hpp"
#endif
#include "panels.hpp"
#include "startup.hpp"
#include "theme.hpp"
#include "widgets.hpp"
#include "world_panel.hpp"
#include "fx_panel.hpp"
#include "process_plugin.hpp"
#include "metadata.hpp"
#include "project_session.hpp"
#include "scene_file.hpp"
#include "scene_import.hpp"
#include "code/code_panel.hpp"
#include "code/source_editor.hpp"
#include <QAbstractButton>
#include <QActionGroup>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLineEdit>
#include <QPushButton>
#include <QCheckBox>
#include <QComboBox>
#include <QJsonArray>
#include <QJsonDocument>
#include <QFile>
#include <QSaveFile>
#include <QTreeWidget>
#include <QDir>
#include <QStandardPaths>
#include <QRandomGenerator>
#include <QSet>
#include <QUuid>
#include <fstream>
#include <sstream>
#include <QApplication>
#include <QCloseEvent>
#include <QElapsedTimer>
#include <QFileDialog>
#include <QFileInfo>
#include <QHash>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLibrary>
#include <QMainWindow>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QScrollArea>
#include <QSettings>
#include <QShortcut>
#include <QStatusBar>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QUndoStack>
#include <QVBoxLayout>
#include <QVulkanInstance>
#include <QWheelEvent>
#include <QWindow>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <map>
#include <memory>
#include <optional>
#include <thread>
#include <tuple>

using sage2::window::Session;
using namespace lab;

class Lab;
class Viewport final : public QWindow {
public:
    explicit Viewport(Lab& lab) : lab_{lab} { setSurfaceType(QSurface::VulkanSurface); }
protected:
    bool event(QEvent*) override;
    void keyPressEvent(QKeyEvent*) override;
    void keyReleaseEvent(QKeyEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void wheelEvent(QWheelEvent*) override;
private:
    Lab& lab_;
    bool dragging_{};
    Qt::MouseButton dragButton_{Qt::NoButton};
    QPointF lastPos_{};
};

namespace {
enum class Tool { Select, Move, Rotate, Scale, Brush };
enum Workspace { Layout = 0, LookDev = 1, Sculpt = 2, WorldEdit = 3 };
constexpr const char* kWorkspaceNames[] = {"Layout", "Look-Dev", "Sculpt", "World"};
constexpr int kWorkspaces = 4;
constexpr const char* kSettingsVersion = "layout/v1";

QString graphicsDescription(const Sage2GraphicsInfo& info) {
    return QString("%1  ·  Vulkan %2.%3").arg(QString::fromUtf8(info.device_name))
        .arg(info.api_version >> 22).arg((info.api_version >> 12) & 1023);
}

bool same(const Pose& a, const Pose& b) {
    return a.position.x == b.position.x && a.position.y == b.position.y && a.position.z == b.position.z &&
           a.rotation.x == b.rotation.x && a.rotation.y == b.rotation.y && a.rotation.z == b.rotation.z &&
           a.rotation.w == b.rotation.w && a.scale.x == b.scale.x && a.scale.y == b.scale.y && a.scale.z == b.scale.z;
}
} // namespace

class Lab final : public QMainWindow {
public:
    Lab(bool test, bool lookdevTest, bool m2Test, bool m3Test, bool m4Test, bool m5Test, bool m6Test, bool m7Test, bool m8Test, std::filesystem::path captures,
        std::filesystem::path gltfPath = {}, std::filesystem::path hdrPath = {}, std::filesystem::path fontPath = {})
        : test_{test}, lookdevTest_{lookdevTest}, m2Test_{m2Test}, m3Test_{m3Test}, m4Test_{m4Test}, m5Test_{m5Test}, m6Test_{m6Test}, m7Test_{m7Test}, m8Test_{m8Test}, captures_{std::move(captures)},
          gltfPath_{std::move(gltfPath)}, hdrPath_{std::move(hdrPath)}, fontPath_{std::move(fontPath)},
          loader_{QStringLiteral(SAGE2_VULKAN_LIBRARY)} {
        if (!automated() && !QCoreApplication::arguments().contains("--import-report"))
            splash_ = StartupSplash::begin();
        setWindowTitle(QStringLiteral("SAGE·Lab"));
        resize(1440, 900);
        setDockOptions(AllowNestedDocks | AllowTabbedDocks | AnimatedDocks);
        setCorner(Qt::BottomLeftCorner, Qt::LeftDockWidgetArea);
        setCorner(Qt::BottomRightCorner, Qt::RightDockWidgetArea);
        // The console exists before the engine so that creation logs land in it.
        console_ = new Console;
        buildPanels();
        buildCentral();
        buildChrome();
        connectPanels();

        if (splash_) splash_->advance(22, tr("Starting the engine…"));
        session_ = std::make_unique<Session>(&engine_log, this, 65536, 16384);
        if (!loader_.load()) throw std::runtime_error(loader_.errorString().toStdString());
        auto proc = loader_.resolve("vkGetInstanceProcAddr");
        if (!proc) throw std::runtime_error("Qt host cannot resolve explicit Vulkan loader");
        std::vector<const char*> extensions;
        const auto available = instance_.supportedExtensions();
        // Request only supported WSI extensions; Qt selects its platform surface.
        constexpr std::array candidates{"VK_KHR_surface", "VK_EXT_metal_surface", "VK_MVK_macos_surface",
            "VK_KHR_win32_surface", "VK_KHR_xcb_surface", "VK_KHR_xlib_surface", "VK_KHR_wayland_surface"};
        for (auto name : candidates) if (available.contains(name)) extensions.push_back(name);
        if (splash_) splash_->advance(36, tr("Initializing Vulkan…"));
        session_->create(reinterpret_cast<std::uint64_t>(proc), extensions, test_ || lookdevTest_ || m2Test_ || m3Test_ || m4Test_ || m5Test_ || m6Test_ || m7Test_ || m8Test_ || projectTest_ || QCoreApplication::arguments().contains("--import-report"));
        instance_.setFlags(QVulkanInstance::NoDebugOutputRedirect);
        instance_.setVkInstance(reinterpret_cast<VkInstance>(session_->info().instance));
        if (!instance_.create()) throw std::runtime_error("Qt cannot adopt engine VkInstance");
        make_viewport();
        const std::string message = "SAGE·Lab connected through C11 ABI · SQLite editor AssetDB · Jolt + C# M2";
        session_->check(session_->core.log(session_->engine, SAGE2_LOG_INFO, {message.data(), static_cast<std::uint32_t>(message.size()), 0}), "C11 log");
        if (splash_) {
            splash_->setGraphics(graphicsDescription(session_->info()));
            splash_->advance(58, tr("Opening the asset library…"));
        }
        initAssetDatabase();
        connectProject();

        if (splash_) splash_->advance(70, tr("Restoring the workspace…"));
        restoreLayout();
        if (splash_) splash_->advance(78, tr("Preparing the viewport…"));
        fpsClock_.start();
        connect(&timer_, &QTimer::timeout, this, [this] { tick(); });
        timer_.start(16);
        if (automated()) watch();
    }
    ~Lab() override {
        shutdown();
        done_ = true;
        if (watchdog_.joinable()) watchdog_.join();
    }

    void requestBlendImport(QString path,QString report={},bool bundle=false) {
        importReport_=std::move(report);
        QTimer::singleShot(1000,this,[this,path,bundle]{
            if (bundle) { clearImportTestScene(); completeBundleImport(path); }
            else startBlendImport(path);
        });
    }

    void detach() {
        if (attached_) { session_->check(session_->graphics.detach_surface(session_->engine), "Qt detach"); attached_ = false; }
    }

    // Keyboard input that reaches the native viewport window.
    void viewportKey(QKeyEvent* e) {
        if (playing_ && attached_) {
            Sage2InputState inp{};
            (void)session_->gameplay.input_get(session_->engine, &inp);
            if (e->key() == Qt::Key_W || e->key() == Qt::Key_Up) inp.move_y = -1.0f;
            else if (e->key() == Qt::Key_S || e->key() == Qt::Key_Down) inp.move_y = 1.0f;
            else if (e->key() == Qt::Key_A || e->key() == Qt::Key_Left) inp.move_x = -1.0f;
            else if (e->key() == Qt::Key_D || e->key() == Qt::Key_Right) inp.move_x = 1.0f;
            else if (e->key() == Qt::Key_Space) inp.buttons |= SAGE2_INPUT_BTN_JUMP;
            else if (e->key() == Qt::Key_R) inp.buttons |= SAGE2_INPUT_BTN_RESET;
            (void)session_->gameplay.input_set(session_->engine, &inp);
            return;
        }
        if (rightMouseHeld_) {
            if (worldOpen_) flyKeys_.insert(e->key()); // integrated per frame, not per key repeat
            else moveCameraKey(e->key());
            return;
        }
        switch (e->key()) {
        case Qt::Key_Q: setTool(Tool::Select); return;
        case Qt::Key_W: setTool(Tool::Move); return;
        case Qt::Key_E: setTool(Tool::Rotate); return;
        case Qt::Key_R: setTool(Tool::Scale); return;
        case Qt::Key_B: if (workspace_ == Sculpt) setTool(Tool::Brush); return;
        case Qt::Key_Escape: select(0); return;
        case Qt::Key_Delete: case Qt::Key_Backspace: removeSelected(); return;
        default: break;
        }
        int dx = 0, dy = 0;
        if (e->key() == Qt::Key_Left) dx = -1;
        else if (e->key() == Qt::Key_Right) dx = 1;
        else if (e->key() == Qt::Key_Up) dy = 1;
        else if (e->key() == Qt::Key_Down) dy = -1;
        if ((dx || dy) && selected_) nudge(dx, dy, e->modifiers() & Qt::ShiftModifier);
    }

    void viewportKeyReleased(QKeyEvent* e) {
        if (!e->isAutoRepeat()) flyKeys_.remove(e->key());
    }

    void viewportMouseDrag(Qt::MouseButton btn, float dx, float dy) {
        if (!attached_) return;
        if (worldOpen_) { dragWorldCamera(btn, static_cast<double>(dx), static_cast<double>(dy)); return; }
        Sage2Camera cam{};
        if (session_->lookdev.camera_get(session_->engine, &cam) != SAGE2_OK) return;
        if (btn == Qt::RightButton) {
            cam.yaw_deg += dx * 0.28f;
            cam.pitch_deg = std::clamp(cam.pitch_deg - dy * 0.28f, -85.0f, 85.0f);
        } else if (btn == Qt::MiddleButton) {
            const float yaw = cam.yaw_deg * 0.0174532925f;
            const float rx = std::cos(yaw), rz = std::sin(yaw);
            cam.position.x -= rx * dx * 0.008f;
            cam.position.z -= rz * dx * 0.008f;
            cam.position.y += dy * 0.008f;
        } else {
            return;
        }
        (void)session_->lookdev.camera_set(session_->engine, &cam);
    }

    void viewportWheel(float delta) {
        if (!attached_) return;
        if (worldOpen_) { dollyWorldCamera(static_cast<double>(delta) / 120.0); return; }
        Sage2Camera cam{};
        if (session_->lookdev.camera_get(session_->engine, &cam) != SAGE2_OK) return;
        const float yaw = cam.yaw_deg * 0.0174532925f;
        const float pitch = cam.pitch_deg * 0.0174532925f;
        const float fx = std::sin(yaw) * std::cos(pitch);
        const float fy = std::sin(pitch);
        const float fz = -std::cos(yaw) * std::cos(pitch);
        const float step = delta * 0.003f;
        cam.position.x += fx * step;
        cam.position.y += fy * step;
        cam.position.z += fz * step;
        (void)session_->lookdev.camera_set(session_->engine, &cam);
    }

    void setRightMouseHeld(bool held) { rightMouseHeld_ = held; if (!held) flyKeys_.clear(); }

    void viewportLeftPress(float nx, float ny, float aspect) {
        if (!attached_ || playing_) return;
        if (worldOpen_ && brushArmed_) {
            if (const auto at = worldRay(static_cast<double>(nx), static_cast<double>(ny), static_cast<double>(aspect))) applyWorldBrush(*at);
            else console_->append(SAGE2_LOG_WARNING, "The brush needs terrain under the cursor.");
            return;
        }
        Sage2WorldPickResult hit{};
        if (session_->viewport.pick_ray_world(session_->engine, nx, ny, aspect, &hit) != SAGE2_OK) return;
        if (hit.gizmo_axis != SAGE2_GIZMO_AXIS_NONE && selected_) {
            activeAxis_ = hit.gizmo_axis;
            hoveredAxis_ = hit.gizmo_axis;
            gizmoPrevNx_ = nx;
            gizmoPrevNy_ = ny;
            syncViewportOverlay();
            return;
        }
        if (hit.entity != SAGE2_INVALID_ENTITY) {
            select(hit.entity);
            if (tool_ == Tool::Select) setTool(Tool::Move);
            else syncViewportOverlay();
        } else {
            select(0);
        }
    }

    void viewportMouseMoveNorm(float nx, float ny, float aspect) {
        if (!attached_ || playing_) return;
        if (activeAxis_ != SAGE2_GIZMO_AXIS_NONE && selected_) {
            const std::uint32_t gmode = currentGizmoMode();
            if (gmode != SAGE2_GIZMO_MODE_NONE) {
                Pose next{};
                if (session_->viewport.gizmo_drag_world(session_->engine, selected_, gmode, activeAxis_,
                                                  gizmoPrevNx_, gizmoPrevNy_, nx, ny, aspect, &next) == SAGE2_OK) {
                    gizmoPrevNx_ = nx;
                    gizmoPrevNy_ = ny;
                    editTransform(selected_, next);
                }
            }
            return;
        }
        if (selected_ && currentGizmoMode() != SAGE2_GIZMO_MODE_NONE) {
            Sage2WorldPickResult hit{};
            if (session_->viewport.pick_ray_world(session_->engine, nx, ny, aspect, &hit) == SAGE2_OK &&
                hit.gizmo_axis != hoveredAxis_) {
                hoveredAxis_ = hit.gizmo_axis;
                syncViewportOverlay();
            }
        }
    }

    void viewportLeftRelease() {
        if (activeAxis_ != SAGE2_GIZMO_AXIS_NONE) {
            activeAxis_ = SAGE2_GIZMO_AXIS_NONE;
            commitEdit();
            syncViewportOverlay();
        }
    }

    bool gizmoDragging() const noexcept { return activeAxis_ != SAGE2_GIZMO_AXIS_NONE; }

private:
    // --------------------------------------------------------- undo commands
    class TransformCommand final : public QUndoCommand {
    public:
        TransformCommand(Lab& lab, Sage2Entity entity, Pose before, Pose after, const QString& text)
            : QUndoCommand(text), lab_{lab}, entity_{entity}, before_{before}, after_{after} {}
        void undo() override { lab_.applyTransform(entity_, before_); }
        void redo() override { if (applied_) lab_.applyTransform(entity_, after_); applied_ = true; }
    private:
        Lab& lab_;
        Sage2Entity entity_;
        Pose before_, after_;
        bool applied_{}; // the edit was already applied live when pushed
    };
    class RenderableCommand final : public QUndoCommand {
    public:
        RenderableCommand(Lab& lab, Sage2Entity entity, std::optional<Sage2Renderable> before, Sage2Renderable after)
            : QUndoCommand("Change renderable"), lab_{lab}, entity_{entity}, before_{before}, after_{after} {}
        void undo() override { if (before_) lab_.applyRenderable(entity_, *before_); }
        void redo() override { lab_.applyRenderable(entity_, after_); }
    private:
        Lab& lab_;
        Sage2Entity entity_;
        std::optional<Sage2Renderable> before_;
        Sage2Renderable after_;
    };
    class RenameCommand final : public QUndoCommand {
    public:
        RenameCommand(Lab& lab, Sage2Entity entity, QString before, QString after)
            : QUndoCommand("Rename"), lab_{lab}, entity_{entity}, before_{std::move(before)}, after_{std::move(after)} {}
        void undo() override { lab_.applyName(entity_, before_); }
        void redo() override { lab_.applyName(entity_, after_); }
    private:
        Lab& lab_;
        Sage2Entity entity_;
        QString before_, after_;
    };

    class WorldOverrideCommand final : public QUndoCommand {
    public:
        // Commands name their world file: a layer outlives closing and reopening it.
        WorldOverrideCommand(Lab& lab, QString file, std::size_t index, WorldOverrideView item, bool add, QUndoCommand* parent = nullptr)
            : QUndoCommand((add ? "Add override: " : "Remove override: ") + worldOverrideTitle(item.desc), parent),
              lab_{lab}, file_{std::move(file)}, index_{index}, item_{item}, add_{add} {}
        void undo() override { lab_.editWorldLayer(file_, index_, item_, !add_); }
        void redo() override { lab_.editWorldLayer(file_, index_, item_, add_); }
    private:
        Lab& lab_;
        QString file_;
        std::size_t index_;
        WorldOverrideView item_;
        bool add_;
    };

    // ------------------------------------------------------------ build UI
    void buildPanels() {
        outliner_ = new Outliner;
        inspector_ = new Inspector;
        content_ = new ContentBrowser;
        library_ = new MaterialLibrary;
        rendererPanel_ = new RendererPanel;
        renderSettings_ = new RenderSettingsPanel;
        telemetryPanel_ = new TelemetryPanel;
        telemetryPanel_->resetPacing = [this] {
            if (session_ && attached_) (void)session_->telemetry.reset_pacing(session_->engine);
        };
        telemetryPanel_->exportGraphJson = [this] {
            if (!session_ || !attached_) return;
            std::uint32_t req = 0;
            if (session_->telemetry.export_graph_json(session_->engine, nullptr, 0, &req) == SAGE2_OK && req > 0) {
                std::string buf(req, '\0');
                if (session_->telemetry.export_graph_json(session_->engine, buf.data(), req, &req) == SAGE2_OK) {
                    console_->append(SAGE2_LOG_INFO, QString("RenderGraph JSON: %1").arg(QString::fromUtf8(buf.c_str())));
                }
            }
        };
        telemetryPanel_->exportTraceJson = [this] {
            if (!session_ || !attached_) return;
            std::uint32_t req = 0;
            if (session_->telemetry.export_trace_json(session_->engine, nullptr, 0, &req) == SAGE2_OK && req > 0) {
                console_->append(SAGE2_LOG_INFO, QString("Chrome Trace JSON ready (%1 bytes)").arg(req));
            }
        };
        gameplayPanel_ = new GameplayPanel;
        shelf_ = new SculptShelf;
        sculptTools_ = new SculptTools;
        worldPanel_ = new WorldPanel;
        worldStream_ = new WorldStreamPanel;
        fxPanel_ = new FxPanel;
        codePanel_ = new CodePanel;

        outlinerDock_ = new PanelDock("Outliner", this);
        outlinerDock_->addPage("Outliner", outliner_);
        rendererDock_ = new PanelDock("Renderer", this);
        rendererDock_->addPage("Render Settings", renderSettings_);
        rendererDock_->addPage("Telemetry (M5)", telemetryPanel_);
        rendererDock_->addPage("Gameplay (M2)", gameplayPanel_);
        rendererDock_->addPage("Renderer", rendererPanel_);
        inspectorDock_ = new PanelDock("Inspector", this);
        inspectorDock_->addPage("Inspector", inspector_);
        libraryDock_ = new PanelDock("Library", this);
        libraryDock_->addPage("Content Library", library_);
        browserDock_ = new PanelDock("Content", this);
        browserDock_->addPage("Content Browser", content_);
        browserDock_->addPage("Console", console_);
        sculptDock_ = new PanelDock("SculptTools", this);
        sculptDock_->addPage("Sculpt Tools", sculptTools_);
        shelfDock_ = new PanelDock("Brushes", this);
        shelfDock_->addPage("Brushes", shelf_);
        worldDock_ = new PanelDock("World", this);
        worldDock_->addPage("World", worldPanel_);
        partitionDock_ = new PanelDock("WorldPartition", this);
        partitionDock_->addPage("World Partition", worldStream_);
        fxDock_ = new PanelDock("PostEffects", this);
        fxDock_->addPage("Post Effects", fxPanel_);
        codeDock_ = new PanelDock("Code", this);
        codeDock_->addPage("Code", codePanel_);
        docks_ = {outlinerDock_, rendererDock_, inspectorDock_, libraryDock_, browserDock_, sculptDock_, shelfDock_, worldDock_, partitionDock_, fxDock_, codeDock_};
        for (auto d : docks_) d->setMinimumWidth(220);
        browserDock_->setMinimumWidth(320);
        inspectorDock_->setMinimumWidth(300);
        sculptDock_->setMinimumWidth(270);
        shelfDock_->setMinimumWidth(320);
        worldDock_->setMinimumWidth(330);
        partitionDock_->setMinimumWidth(520);
        // Layouts saved before these docks existed do not mention them.
        fxDock_->setMinimumWidth(330);
        for (auto d : {worldDock_, partitionDock_, fxDock_}) d->hide();
    }

    void buildCentral() {
        auto central = new QWidget;
        auto v = new QVBoxLayout(central);
        v->setContentsMargins(0, 0, 0, 0);
        v->setSpacing(0);

        auto header = new QWidget;
        header->setObjectName("viewHeader");
        header->setAttribute(Qt::WA_StyledBackground);
        header->setFixedHeight(32);
        auto h = new QHBoxLayout(header);
        h->setContentsMargins(10, 0, 6, 0);
        h->setSpacing(8);
        auto sceneIcon = new QLabel;
        sceneIcon->setPixmap(pixmap(Glyph::Scene, theme::accentHi, 14, devicePixelRatioF()));
        h->addWidget(sceneIcon);
        crumb_ = new QLabel("<span style='color:#d9dbe1; font-weight:600'>Showcase Scene</span>"
                            "<span style='color:#62666f'>&nbsp;&nbsp;/&nbsp;&nbsp;Clip-space preview</span>");
        h->addWidget(crumb_);
        h->addStretch(1);
        resolution_ = label({}, "mono");
        h->addWidget(resolution_);
        drawPill_ = new StatusPill;
        h->addWidget(drawPill_);
        h->addWidget(toolButton(Glyph::Capture, "Capture viewport to disk (F12)", [this] { captureRequested_ = true; }));
        v->addWidget(header);

        auto body = new QHBoxLayout;
        body->setSpacing(0);
        auto rail = new QWidget;
        rail->setObjectName("toolRail");
        rail->setAttribute(Qt::WA_StyledBackground);
        rail->setFixedWidth(38);
        auto r = new QVBoxLayout(rail);
        r->setContentsMargins(4, 6, 4, 6);
        r->setSpacing(3);
        const std::array<std::tuple<Tool, Glyph, const char*>, 5> tools{{
            {Tool::Select, Glyph::Select, "Select (Q)"}, {Tool::Move, Glyph::Move, "Move (W) · arrows nudge, Shift ×5"},
            {Tool::Rotate, Glyph::Rotate, "Rotate (E) · arrows spin about Z"}, {Tool::Scale, Glyph::Scale, "Scale (R) · arrows scale uniformly"},
            {Tool::Brush, Glyph::Brush, "Sculpt brush (B)"}}};
        for (auto [tool, glyph, tip] : tools) {
            auto b = toolButton(glyph, tip, [this, tool] { setTool(tool); });
            b->setCheckable(true);
            b->setIconSize({18, 18});
            r->addWidget(b);
            railButtons_[static_cast<std::size_t>(tool)] = b;
        }
        r->addStretch(1);
        body->addWidget(rail);

        auto frame = new QFrame;
        frame->setObjectName("viewFrame");
        frameLayout_ = new QVBoxLayout(frame);
        frameLayout_->setContentsMargins(0, 0, 0, 0);
        body->addWidget(frame, 1);
        v->addLayout(body, 1);
        setCentralWidget(central);
    }

    void buildChrome() {
        // Main toolbar: identity, workspace switcher, history, primary action.
        auto bar = addToolBar("Main");
        bar->setObjectName("mainBar");
        bar->setMovable(false);
        bar->setFloatable(false);
        bar->setIconSize({16, 16});
        bar->toggleViewAction()->setVisible(false);
        auto logo = new QLabel;
        logo->setPixmap(QApplication::windowIcon().pixmap(QSize(20, 20), devicePixelRatioF()));
        logo->setContentsMargins(2, 0, 4, 0);
        bar->addWidget(logo);
        auto brand = new QLabel("SAGE·LAB");
        brand->setObjectName("brand");
        bar->addWidget(brand);
        projectLabel_ = new QLabel("Showcase");
        projectLabel_->setObjectName("brandSub");
        bar->addWidget(projectLabel_);
        auto spacerL = new QWidget;
        spacerL->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
        bar->addWidget(spacerL);
        workspaces_ = new Segmented;
        workspaces_->add("Layout", Glyph::Layout, "Scene layout workspace (Ctrl+1)");
        workspaces_->add("Look-Dev", Glyph::LookDev, "Materials and rendering workspace (Ctrl+2)");
        workspaces_->add("Sculpt", Glyph::Sculpt, "Asset sculpting workspace (Ctrl+3)");
        workspaces_->add("World", Glyph::World, "Streamed open-world workspace (Ctrl+4)");
        workspaces_->changed = [this](int i) { switchWorkspace(i); };
        bar->addWidget(workspaces_);
        auto spacerR = new QWidget;
        spacerR->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
        bar->addWidget(spacerR);
        auto undo = toolButton(Glyph::Undo, "Undo (Ctrl+Z)", [this] { commitEdit(); undo_.undo(); });
        auto redo = toolButton(Glyph::Redo, "Redo (Ctrl+Shift+Z)", [this] { undo_.redo(); });
        undo->setEnabled(false);
        redo->setEnabled(false);
        connect(&undo_, &QUndoStack::canUndoChanged, undo, &QWidget::setEnabled);
        connect(&undo_, &QUndoStack::canRedoChanged, redo, &QWidget::setEnabled);
        connect(&undo_, &QUndoStack::undoTextChanged, undo, [undo](const QString& t) { undo->setToolTip(t.isEmpty() ? "Undo (Ctrl+Z)" : "Undo " + t + " (Ctrl+Z)"); });
        bar->addWidget(undo);
        bar->addWidget(redo);
        bar->addSeparator();
        bar->addWidget(toolButton(Glyph::Refresh, "Refresh scene from engine (F5)", [this] { if (attached_) snapshots(); }));
        auto capture = new QToolButton;
        capture->setObjectName("primary");
        capture->setText("Capture");
        capture->setIcon(icon(Glyph::Capture, Qt::white));
        capture->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        capture->setToolTip("Capture the viewport through a GPU readback (F12)");
        capture->setCursor(Qt::PointingHandCursor);
        connect(capture, &QToolButton::clicked, this, [this] { captureRequested_ = true; });
        bar->addWidget(capture);

        // Menus.
        auto file = menuBar()->addMenu("&File");
        file->addAction(icon(Glyph::Folder, theme::accentHi), "Open Project...", QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_O), this, [this] { openProjectDialog(); });
        recentMenu_ = file->addMenu("Recent Projects");
        connect(recentMenu_, &QMenu::aboutToShow, this, [this] { fillRecentMenu(); });
        buildScripts_ = file->addAction("Build Project Scripts", QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_B), this, [this] { buildProjectScripts(); });
        openSource_ = file->addAction("Open Project Source…", QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_O), this, [this] {
            showCode();
            codePanel_->openDialog();
        });
        closeProject_ = file->addAction("Close Project", this, [this] { closeProject(); });
        buildScripts_->setEnabled(false);
        openSource_->setEnabled(false);
        closeProject_->setEnabled(false);
        file->addSeparator();
        file->addAction(icon(Glyph::Folder), "Open Scene (.sage2scene)...", QKeySequence::Open, this, [this] { openSceneDialog(); });
        file->addAction(icon(Glyph::Folder), "Save Scene (.sage2scene)...", this, [this] { saveSceneDialog(); });
        auto* save = new QShortcut(QKeySequence::Save, this);
        connect(save, &QShortcut::activated, this, [this] {
            if (codePanel_->isAncestorOf(QApplication::focusWidget()) && codePanel_->current()) codePanel_->saveCurrent();
            else saveSceneDialog();
        });
        file->addSeparator();
        file->addAction(icon(Glyph::Refresh), "Reimport SQLite Assets", this, [this] { reimportAssetDb(); });
        file->addAction(icon(Glyph::Mesh, theme::accentHi), "Cook & Export Binary Manifest...", this, [this] { cookManifestDialog(); });
        file->addSeparator();
        file->addAction(icon(Glyph::Capture), "Capture Viewport", QKeySequence(Qt::Key_F12), this, [this] { captureRequested_ = true; });
        file->addSeparator();
        file->addAction("Close Window", QKeySequence::Close, this, &QWidget::close);

        file->addAction("Import Blender Scene (.blend)...",this,[this] {
            const auto path=QFileDialog::getOpenFileName(this,"Import Blender Scene",{},"Blender scenes (*.blend)");
            if (!path.isEmpty()) startBlendImport(path);
        });
        file->addAction("Configure Blender Import...",this,[this]{configureBlenderImport();});
        file->addAction("Cancel Blender Import",this,[this]{importer_.cancel();});
        auto edit = menuBar()->addMenu("&Edit");
        auto undoAction = undo_.createUndoAction(this, "Undo");
        undoAction->setShortcut(QKeySequence::Undo);
        undoAction->setIcon(icon(Glyph::Undo));
        connect(undoAction, &QAction::triggered, this, [this] { commitEdit(); });
        auto redoAction = undo_.createRedoAction(this, "Redo");
        redoAction->setShortcut(QKeySequence::Redo);
        redoAction->setIcon(icon(Glyph::Redo));
        edit->addAction(undoAction);
        edit->addAction(redoAction);
        edit->addSeparator();
        edit->addAction(icon(Glyph::Duplicate), "Duplicate", QKeySequence(Qt::CTRL | Qt::Key_D), this, [this] { duplicateSelected(); });
        edit->addAction("Rename", QKeySequence(Qt::Key_F2), this, [this] { outliner_->beginRename(); });
        edit->addAction(icon(Glyph::Trash), "Delete", QKeySequence::Delete, this, [this] { removeSelected(); });
        addPreferences(*edit, *this);
        auto* sizes = edit->addMenu("Interface Scale");
        auto* scaleActions = new QActionGroup(sizes);
        for (int percent = 75; percent <= 200; percent += 25) {
            auto* action = sizes->addAction(QString::number(percent) + '%');
            action->setCheckable(true);
            action->setChecked(theme::scalePercent() == percent);
            scaleActions->addAction(action);
            connect(action, &QAction::triggered, this, [this, percent] {
                QSettings{}.setValue("appearance/scale", percent);
                statusBar()->showMessage("Interface scale applies the next time SAGE·Lab opens.", 5000);
            });
        }

        auto scene = menuBar()->addMenu("&Scene");
        scene->addAction(icon(Glyph::LookDev, theme::accentHi), "Load M1 Look-Dev Showcase", this, [this] { loadShowcaseScene(); });
        scene->addAction(icon(Glyph::Material, theme::accentHi), "Load Glass Dragon Showcase (OBJ)", this, [this] { loadGlassDragonShowcase(); });
        scene->addAction(icon(Glyph::Mesh, theme::mesh), "Import Mesh (glTF / GLB / OBJ)...", this, [this] { importGltfDialog(); });
        scene->addAction(icon(Glyph::Texture, theme::texture), "Load HDR Skybox...", this, [this] { loadSkyboxDialog(); });
        scene->addSeparator();
        scene->addAction(icon(Glyph::Entity), "Add Empty Entity", QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_N), this, [this] { addEntity(false); });
        scene->addAction(icon(Glyph::Mesh, theme::mesh), "Add Triangle Renderable", this, [this] { addEntity(true); });
        scene->addSeparator();
        scene->addAction(icon(Glyph::World, theme::accentHi), "Open World...", this, [this] {
            const auto file = QFileDialog::getOpenFileName(this, "Open World", QFileInfo(worldPanel_->path()).absolutePath(), "SAGE2 World (*.sage2world)");
            if (file.isEmpty()) return;
            workspaces_->setCurrent(WorldEdit);
            openWorld(file);
        });
        scene->addAction("Close World", this, [this] { closeWorld(); });
        scene->addSeparator();
        scene->addAction(icon(Glyph::Shader, theme::shader), "Hot-Reload Shaders", QKeySequence(Qt::CTRL | Qt::Key_R), this, [this] { hotReloadShaders(); });
        scene->addAction(icon(Glyph::Refresh), "Refresh From Engine", QKeySequence(Qt::Key_F5), this, [this] { if (attached_) snapshots(); });

        auto view = menuBar()->addMenu("&View");
        const char* toolNames[] = {"Select", "Move", "Rotate", "Scale", "Sculpt Brush"};
        const Glyph toolGlyphs[] = {Glyph::Select, Glyph::Move, Glyph::Rotate, Glyph::Scale, Glyph::Brush};
        const QKeySequence toolKeys[] = {Qt::Key_Q, Qt::Key_W, Qt::Key_E, Qt::Key_R, Qt::Key_B};
        for (int i = 0; i < 5; ++i) {
            auto a = view->addAction(icon(toolGlyphs[i]), toolNames[i], toolKeys[i], this, [this, i] { setTool(static_cast<Tool>(i)); });
            a->setShortcutContext(Qt::WindowShortcut);
        }
        view->addSeparator();
        view->addAction(icon(Glyph::Shader, theme::shader), "Post Effects", QKeySequence(Qt::CTRL | Qt::Key_E), this, [this] { showEffects(!fxDock_->isVisible()); });
        auto panels = view->addMenu("Panels");
        for (auto d : docks_) panels->addAction(d->toggleViewAction());

        auto window = menuBar()->addMenu("&Window");
        constexpr Glyph workspaceGlyphs[] = {Glyph::Layout, Glyph::LookDev, Glyph::Sculpt, Glyph::World};
        for (int i = 0; i < kWorkspaces; ++i)
            window->addAction(icon(workspaceGlyphs[i]), QString("%1 Workspace").arg(kWorkspaceNames[i]),
                              QKeySequence(Qt::CTRL | static_cast<Qt::Key>(Qt::Key_1 + i)), this, [this, i] { workspaces_->setCurrent(i); switchWorkspace(i); });
        window->addSeparator();
        window->addAction(icon(Glyph::Reset), "Reset Current Workspace", this, [this] { applyDefaultLayout(workspace_); });

        auto help = menuBar()->addMenu("&Help");
        help->addAction(icon(Glyph::Info), "About SAGE·Lab", this, [this] {
            QMessageBox about(this);
            about.setWindowTitle("About SAGE·Lab");
            about.setIconPixmap(QApplication::windowIcon().pixmap(QSize(96, 96), devicePixelRatioF()));
            about.setText(
                "<b>SAGE·Lab</b><br>SAGE2 editor · Qt Widgets (LGPLv3, dynamically linked) · MPL-2.0<br><br>"
                "Talks to the engine only through the C11 ABI.<br><br>"
                "Scintilla and Lexilla · HPND<br>Inter, Noto Sans JP, Maple Mono, Newsreader, Gruppo · OFL 1.1<br>Lucide · ISC and MIT");
            if (!theme::readingFont().isEmpty()) {
                QFont font = about.font();
                font.setFamily(theme::readingFont());
                about.setFont(font);
            }
            about.exec();
        });

        // Status bar.
        status_ = new QLabel;
        statusBar()->addWidget(status_, 1);
        validation_ = new StatusPill;
        statusBar()->addPermanentWidget(validation_);
        device_ = new QLabel;
        statusBar()->addPermanentWidget(device_);
        fpsLabel_ = new QLabel;
        fpsLabel_->setMinimumWidth(110);
        statusBar()->addPermanentWidget(fpsLabel_);
        statusBar()->setSizeGripEnabled(false);
        setTool(Tool::Select);
    }

    void connectPanels() {
        outliner_->selected = [this](Sage2Entity e) { select(e); };
        outliner_->renamed = [this](Sage2Entity e, QString name) { rename(e, std::move(name)); };
        outliner_->addEmpty = [this] { addEntity(false); };
        outliner_->addRenderable = [this] { addEntity(true); };
        outliner_->duplicate = [this] { duplicateSelected(); };
        outliner_->remove = [this] { removeSelected(); };
        inspector_->transformEdited = [this](Sage2Entity e, Pose t) { editTransform(e, t); };
        inspector_->transformCommitted = [this] { commitEdit(); };
        inspector_->transformReset = [this](Sage2Entity e, Pose t) {
            commitEdit();
            if (auto before = cached(e)) undo_.push(new TransformCommand(*this, e, before->transform, t, "Reset transform"));
            applyTransform(e, t);
        };
        inspector_->renamed = [this](Sage2Entity e, QString name) { rename(e, std::move(name)); };
        inspector_->renderableChanged = [this](Sage2Entity e, Sage2Renderable r) {
            commitEdit();
            const auto view = cached(e);
            std::optional<Sage2Renderable> before;
            if (view && view->hasRenderable) before = view->renderable;
            undo_.push(new RenderableCommand(*this, e, before, r));
        };
        inspector_->materialEdited = [this](Sage2AssetHandle mat, Sage2MaterialParams p) {
            if (!attached_) return;
            if (session_->lookdev.material_set(session_->engine, mat, &p) != SAGE2_OK) {
                console_->append(SAGE2_LOG_WARNING, "Material update rejected by engine.");
            }
        };
        renderSettings_->settingsChanged = [this](const Sage2RenderSettings& s) {
            if (!attached_) return;
            if (session_->lookdev.settings_set(session_->engine, &s) != SAGE2_OK) {
                console_->append(SAGE2_LOG_WARNING, "Render settings rejected by engine.");
            }
        };
        renderSettings_->postSettingsChanged = [this](const Sage2PostSettings& p) {
            if (!attached_) return;
            if (session_->lookdev.post_set(session_->engine, &p) != SAGE2_OK) {
                console_->append(SAGE2_LOG_WARNING, "Post/atmosphere settings rejected by engine.");
            }
        };
        renderSettings_->atmosphereChanged = [this](const Sage2AtmosphereSettings& a) {
            if (!attached_) return;
            if (session_->atmosphere.settings_set(session_->engine, &a) != SAGE2_OK) {
                console_->append(SAGE2_LOG_WARNING, "Physical atmosphere settings rejected by engine.");
            } else {
                refreshGpuHud();
            }
        };
        renderSettings_->hudToggled = [this](bool on) {
            hudEnabled_ = on;
            refreshGpuHud();
        };
        renderSettings_->spawnSplineTrack = [this] { spawnSplineMesh(SAGE2_SPLINE_EXTRUDE_ROAD); };
        renderSettings_->spawnSplineTube = [this] { spawnSplineMesh(SAGE2_SPLINE_EXTRUDE_TUBE); };
        renderSettings_->loadCourtyardM6 = [this] {
            if (!session_ || !attached_) return;
            if (session_->visbuf.build_courtyard_showcase(session_->engine, 20u) == SAGE2_OK) {
                Sage2RenderSettings rs{};
                if (session_->lookdev.settings_get(session_->engine, &rs) == SAGE2_OK) renderSettings_->setSettings(rs);
                console_->append(SAGE2_LOG_INFO, "Loaded M6 20M-Poly Pagoda Courtyard (GPU Visibility Buffer + 64 KiB VRAM Pages)");
            }
        };
        renderSettings_->loadFirelitCourtyardM7 = [this] {
            if (!session_ || !attached_) return;
            if (session_->lighting.build_firelit_courtyard_showcase(session_->engine, 20u) == SAGE2_OK) {
                Sage2RenderSettings rs{};
                if (session_->lookdev.settings_get(session_->engine, &rs) == SAGE2_OK) renderSettings_->setSettings(rs);
                Sage2LightingSettings ls{};
                if (session_->lighting.settings_get(session_->engine, &ls) == SAGE2_OK) renderSettings_->setLightingSettings(ls);
                console_->append(SAGE2_LOG_INFO, "Loaded M7 Firelit Rain-Slicked Courtyard (Toggleable Hybrid RT + SVGF + TAA + Reference PT Oracle)");
            }
        };
        renderSettings_->lightingRtToggled = [this](bool on) {
            if (!session_ || !attached_) return;
            if (session_->lighting.set_rt_enabled(session_->engine, on ? 1u : 0u) == SAGE2_OK) {
                Sage2RenderSettings rs{};
                if (session_->lookdev.settings_get(session_->engine, &rs) == SAGE2_OK) renderSettings_->setSettings(rs);
                Sage2LightingSettings ls{};
                if (session_->lighting.settings_get(session_->engine, &ls) == SAGE2_OK) renderSettings_->setLightingSettings(ls);
                worldPanel_->setRt(on);
            }
        };
        renderSettings_->lightingSettingsChanged = [this](const Sage2LightingSettings& s) {
            if (!session_ || !attached_) return;
            (void)session_->lighting.settings_set(session_->engine, &s);
        };
        renderSettings_->visBufDebugChanged = [this](std::uint32_t mode) {
            if (!session_ || !attached_) return;
            Sage2VisBufSettings vbs{};
            if (session_->visbuf.settings_get(session_->engine, &vbs) == SAGE2_OK) {
                vbs.debug_mode = mode;
                (void)session_->visbuf.settings_set(session_->engine, &vbs);
            }
        };
        renderSettings_->resetAccumulation = [this] {
            if (attached_) (void)session_->lookdev.reset_accumulation(session_->engine);
        };
        renderSettings_->loadShowcase = [this] { loadShowcaseScene(); };
        renderSettings_->importGltf = [this] { importGltfDialog(); };
        renderSettings_->loadSkybox = [this] { loadSkyboxDialog(); };
        renderSettings_->reloadShaders = [this] { hotReloadShaders(); };
        gameplayPanel_->playToggled = [this] { togglePlayMode(); };
        gameplayPanel_->hotReload = [this] { hotReloadGameplay(); };
        gameplayPanel_->loadGlassDragon = [this] { loadGlassDragonShowcase(); };
        gameplayPanel_->saveScene = [this] { saveSceneDialog(); };
        gameplayPanel_->openScene = [this] { openSceneDialog(); };
        gameplayPanel_->cookManifest = [this] { cookManifestDialog(); };
        gameplayPanel_->propertyEdited = [this](std::uint32_t tid, std::uint32_t pidx, float val) {
            if (!attached_) return;
            if (session_->gameplay.script_property_set_f32(session_->engine, tid, pidx, val) != SAGE2_OK) {
                console_->append(SAGE2_LOG_WARNING, "Script property update rejected by engine.");
            }
        };
        connectWorldPanels();
        content_->selected = [this](Sage2AssetGuid guid) { selectAsset(guid); };
        library_->selected = [this](Sage2AssetGuid guid) { selectAsset(guid); };
        shelf_->changed = [this](const BrushState& s) {
            setTool(Tool::Brush);
            status_->setText(QString("Sculpt · %1 · size %2 · focal %3 · intensity %4 · %5 · symmetry %6%7%8")
                .arg(s.brush).arg(s.size).arg(s.focalShift).arg(s.intensity).arg(s.subtract ? "subtract" : "add")
                .arg(s.symmetry[0] ? "X" : "").arg(s.symmetry[1] ? "Y" : "").arg(s.symmetry[2] ? "Z" : ""));
        };
        sculptTools_->action = [this](const QString& name) {
            console_->append(SAGE2_LOG_WARNING, QString("Sculpt: “%1” needs editable mesh data, which the engine does not expose yet.").arg(name));
            browserDock_->setCurrent(1);
        };
    }

    // -------------------------------------------------------- post effects
    // Beside the inspector column of whichever workspace is open.
    void showEffects(bool on) {
        if (!on) { fxDock_->hide(); return; }
        auto beside = workspace_ == WorldEdit ? worldDock_ : inspectorDock_;
        if (dockWidgetArea(fxDock_) == Qt::NoDockWidgetArea) {
            addDockWidget(Qt::RightDockWidgetArea, fxDock_);
            if (beside->isVisible() && !beside->isFloating()) splitDockWidget(beside, fxDock_, width() >= 1700 ? Qt::Horizontal : Qt::Vertical);
        }
        fxDock_->show();
        fxDock_->raise();
        if (beside->isVisible() && width() < 1700) resizeDocks({beside, fxDock_}, {height() * 30 / 100, height() * 60 / 100}, Qt::Vertical);
        refreshEffects();
    }

    QString fxLog(Sage2FxEffect effect) const {
        std::uint32_t length = 0;
        if (session_->fx.log(session_->engine, effect, nullptr, 0, &length) != SAGE2_OK || !length) return {};
        std::string text(length, '\0');
        return session_->fx.log(session_->engine, effect, text.data(), length, &length) == SAGE2_OK ? QString::fromUtf8(text.data(), static_cast<qsizetype>(length)) : QString();
    }

    void refreshEffects() {
        if (!attached_) return;
        fxClock_.start();
        const auto& fx = session_->fx;
        Sage2FxStats stats{};
        const auto status = fx.stats(session_->engine, &stats);
        fxPanel_->setAvailable(status != SAGE2_GRAPHICS_UNSUPPORTED);
        if (status != SAGE2_OK) return;
        std::uint32_t count = 0;
        std::vector<FxEffect> effects;
        if (fx.effects(session_->engine, nullptr, 0, &count) == SAGE2_OK && count) {
            std::vector<Sage2FxEffectInfo> info(count);
            if (fx.effects(session_->engine, info.data(), count, &count) == SAGE2_OK)
                for (const auto& e : info) effects.push_back({e, e.compiled ? QString() : fxLog(e.id)});
        }
        std::vector<Sage2FxTechniqueInfo> techniques;
        if (fx.techniques(session_->engine, nullptr, 0, &count) == SAGE2_OK && count) {
            techniques.resize(count);
            if (fx.techniques(session_->engine, techniques.data(), count, &count) != SAGE2_OK) techniques.clear();
        }
        fxPanel_->setStats(stats);
        fxPanel_->setEffects(std::move(effects));
        fxPanel_->setTechniques(std::move(techniques));
        if (std::exchange(fxReloads_, stats.reloads) != stats.reloads) showUniforms(fxPanel_->currentEffect()); // a file changed on disk
    }

    void showUniforms(Sage2FxEffect effect) {
        std::vector<FxUniform> out;
        std::uint32_t count = 0;
        if (effect && session_->fx.uniforms(session_->engine, effect, nullptr, 0, &count) == SAGE2_OK && count) {
            std::vector<Sage2FxUniformInfo> info(count);
            if (session_->fx.uniforms(session_->engine, effect, info.data(), count, &count) == SAGE2_OK)
                for (std::uint32_t i = 0; i < count; ++i) {
                    FxUniform u{info[i], {}};
                    (void)session_->fx.uniform_get(session_->engine, effect, i, 0, std::clamp(info[i].components, 1u, 16u), &u.value);
                    out.push_back(u);
                }
        }
        fxPanel_->setUniforms(effect, {}, std::move(out));
    }

    static QString fxDirectory() { return QStringLiteral(SAGE2_SOURCE_DIR "/shaders/fx"); }

    bool loadEffect(const QString& path) {
        if (!attached_) return false;
        if (!std::exchange(fxSearchPath_, true)) (void)session_->fx.add_search_path(session_->engine, utf8(fxDirectory().toUtf8()));
        Sage2FxEffect effect{};
        const auto status = session_->fx.load(session_->engine, utf8(path.toUtf8()), &effect);
        if (status != SAGE2_OK && status != SAGE2_ERROR_ALREADY_EXISTS) {
            const auto log = fxLog(SAGE2_FX_INVALID_EFFECT).trimmed();
            fxPanel_->setMessage(QString("%1 did not compile. %2").arg(QFileInfo(path).fileName(), log), true);
            console_->append(SAGE2_LOG_ERROR, QString("Effect %1: %2").arg(path, log));
            return false;
        }
        if (status == SAGE2_OK) { // adding an effect is asking to see it
            std::uint32_t count = 0;
            std::vector<Sage2FxTechniqueInfo> all;
            if (session_->fx.techniques(session_->engine, nullptr, 0, &count) == SAGE2_OK) all.resize(count);
            if (count && session_->fx.techniques(session_->engine, all.data(), count, &count) == SAGE2_OK)
                for (const auto& t : all)
                    if (t.effect == effect && !t.hidden) (void)session_->fx.technique_enable(session_->engine, effect, {t.name, static_cast<std::uint32_t>(std::strlen(t.name)), 0}, 1u);
        }
        fxPanel_->setMessage({}, false);
        refreshEffects();
        fxPanel_->select(effect);
        return true;
    }

    void connectEffects() {
        const auto failed = [this](Sage2Result status, const QString& what) {
            if (status == SAGE2_OK) fxPanel_->setMessage({}, false);
            else fxPanel_->setMessage(QString("%1: %2").arg(what, fxLog(SAGE2_FX_INVALID_EFFECT).trimmed()), true);
            return status != SAGE2_OK;
        };
        fxPanel_->toggledAll = [this](bool on) {
            Sage2FxSettings s{};
            if (!attached_ || session_->fx.settings_get(session_->engine, &s) != SAGE2_OK) return;
            s.enabled = on ? 1u : 0u;
            (void)session_->fx.settings_set(session_->engine, &s);
        };
        fxPanel_->addFile = [this] {
            const auto files = QFileDialog::getOpenFileNames(this, "Add Effect", fxDirectory(), "ReShade FX (*.fx)");
            for (const auto& f : files) (void)loadEffect(f);
        };
        // Deferred where the signal comes from the list this rebuilds.
        fxPanel_->selected = [this](Sage2FxEffect e) { QTimer::singleShot(0, this, [this, e] { if (attached_ && fxPanel_->currentEffect() == e) showUniforms(e); }); };
        fxPanel_->unload = [this](Sage2FxEffect e) { if (attached_ && session_->fx.unload(session_->engine, e) == SAGE2_OK) refreshEffects(); };
        fxPanel_->reloadAll = [this, failed] { if (!attached_) return; (void)failed(session_->fx.reload(session_->engine, SAGE2_FX_INVALID_EFFECT), "Reload"); refreshEffects(); };
        fxPanel_->techniqueToggled = [this, failed](Sage2FxEffect e, const QString& name, bool on) {
            if (attached_) (void)failed(session_->fx.technique_enable(session_->engine, e, utf8(name.toUtf8()), on ? 1u : 0u), name);
        };
        fxPanel_->techniqueMoved = [this, failed](Sage2FxEffect e, const QString& name, int by) {
            std::uint32_t count = 0;
            if (!attached_ || session_->fx.techniques(session_->engine, nullptr, 0, &count) != SAGE2_OK || !count) return;
            std::vector<Sage2FxTechniqueInfo> all(count);
            if (session_->fx.techniques(session_->engine, all.data(), count, &count) != SAGE2_OK) return;
            const auto key = name.toUtf8();
            const auto it = std::find_if(all.begin(), all.end(), [&](const auto& t) { return t.effect == e && key == t.name; });
            const auto at = it - all.begin();
            auto to = at + by;
            while (to >= 0 && to < static_cast<std::ptrdiff_t>(count) && all[static_cast<std::size_t>(to)].hidden) to += by; // step over what the list does not show
            if (it == all.end() || to < 0 || to >= static_cast<std::ptrdiff_t>(count)) return;
            (void)failed(session_->fx.technique_move(session_->engine, e, utf8(key), static_cast<std::uint32_t>(to)), name);
            refreshEffects();
        };
        fxPanel_->uniformChanged = [this](Sage2FxEffect e, std::uint32_t index, std::uint32_t first, Sage2FxValue v, std::uint32_t n) {
            if (attached_) (void)session_->fx.uniform_set(session_->engine, e, index, first, n, &v);
        };
        fxPanel_->uniformReset = [this](Sage2FxEffect e, std::uint32_t index) {
            if (!attached_ || session_->fx.uniform_reset(session_->engine, e, index) != SAGE2_OK) return;
            QTimer::singleShot(0, this, [this, e] { if (fxPanel_->currentEffect() == e) showUniforms(e); });
        };
        fxPanel_->savePreset = [this, failed] {
            auto file = QFileDialog::getSaveFileName(this, "Save Preset", QDir::home().filePath("SAGE2.ini"), "ReShade preset (*.ini)");
            if (!file.isEmpty() && attached_) (void)failed(session_->fx.preset_save(session_->engine, utf8(file.toUtf8())), "Save preset");
        };
        fxPanel_->loadPreset = [this, failed] {
            const auto file = QFileDialog::getOpenFileName(this, "Load Preset", QDir::homePath(), "ReShade preset (*.ini)");
            if (file.isEmpty() || !attached_) return;
            (void)failed(session_->fx.preset_load(session_->engine, utf8(file.toUtf8())), "Load preset");
            refreshEffects();
            showUniforms(fxPanel_->currentEffect());
        };
    }

    // ---------------------------------------------------------- workspaces
    // Hidden before they are removed: Qt keeps a placeholder for a removed dock, and
    // one that was visible comes back with the next saved arrangement.
    void clearDocks() {
        for (auto d : docks_) { d->hide(); removeDockWidget(d); }
    }

    void applyDefaultLayout(int ws) {
        clearDocks();
        for (auto d : docks_) d->setFloating(false);
        auto place = [this](PanelDock* d, Qt::DockWidgetArea area, Qt::Orientation o = Qt::Vertical) {
            addDockWidget(area, d, o);
            d->show();
        };
        if (ws == Sculpt) {
            place(sculptDock_, Qt::LeftDockWidgetArea);
            place(inspectorDock_, Qt::RightDockWidgetArea);
            place(shelfDock_, Qt::BottomDockWidgetArea);
            resizeDocks({sculptDock_, inspectorDock_}, {280, 330}, Qt::Horizontal);
            resizeDocks({shelfDock_}, {150}, Qt::Vertical);
            setTool(Tool::Brush);
        } else if (ws == WorldEdit) {
            place(worldDock_, Qt::RightDockWidgetArea);
            place(partitionDock_, Qt::BottomDockWidgetArea);
            resizeDocks({worldDock_}, {350}, Qt::Horizontal);
            resizeDocks({partitionDock_}, {std::clamp(height() * 36 / 100, 260, 380)}, Qt::Vertical);
            if (tool_ == Tool::Brush) setTool(Tool::Select);
        } else {
            place(outlinerDock_, Qt::LeftDockWidgetArea);
            place(rendererDock_, Qt::LeftDockWidgetArea);
            if (ws == LookDev) place(libraryDock_, Qt::RightDockWidgetArea);
            place(inspectorDock_, Qt::RightDockWidgetArea);
            place(browserDock_, Qt::BottomDockWidgetArea);
            resizeDocks({outlinerDock_, inspectorDock_}, {260, 330}, Qt::Horizontal);
            resizeDocks({outlinerDock_, rendererDock_}, {ws == LookDev ? 360 : 420, 320}, Qt::Vertical);
            if (ws == LookDev) resizeDocks({libraryDock_, inspectorDock_}, {420, 360}, Qt::Vertical);
            resizeDocks({browserDock_}, {ws == LookDev ? 170 : 220}, Qt::Vertical);
            browserDock_->setCurrent(ws == LookDev ? 1 : 0);
            if (tool_ == Tool::Brush) setTool(Tool::Select);
        }
    }

    void switchWorkspace(int ws) {
        if (ws == workspace_ && layoutReady_) return;
        if (layoutReady_) states_[workspace_] = saveState();
        workspace_ = ws;
        clearDocks();
        if (states_.contains(ws) && restoreState(states_[ws])) {
            if (ws == Sculpt) setTool(Tool::Brush);
            else if (tool_ == Tool::Brush) setTool(Tool::Select);
        } else {
            applyDefaultLayout(ws);
        }
        railButtons_[static_cast<std::size_t>(Tool::Brush)]->setVisible(ws == Sculpt);
        layoutReady_ = true;
        status_->setText(QString("%1 workspace").arg(kWorkspaceNames[ws]));
    }

    // Self-tests neither depend on nor overwrite the user's saved layout.
    bool automated() const noexcept { return test_ || lookdevTest_ || m2Test_ || m3Test_ || m4Test_ || m5Test_ || m6Test_ || m7Test_ || m8Test_ || projectTest_; }

    void restoreLayout() {
        int ws = (test_ ? Layout : LookDev);
        if (!automated()) {
            QSettings settings("SAGE2", "SAGE·Lab");
            settings.beginGroup(kSettingsVersion);
            restoreGeometry(settings.value("geometry").toByteArray());
            for (int i = 0; i < kWorkspaces; ++i)
                if (auto s = settings.value(QString("workspace%1").arg(i)).toByteArray(); !s.isEmpty()) states_[i] = s;
            ws = std::clamp(settings.value("current", static_cast<int>(LookDev)).toInt(), 0, kWorkspaces - 1);
        }
        workspaces_->setCurrent(ws);
        switchWorkspace(ws);
    }

    void saveLayout() {
        if (automated() || !layoutReady_) return;
        states_[workspace_] = saveState();
        QSettings settings("SAGE2", "SAGE·Lab");
        settings.beginGroup(kSettingsVersion);
        settings.setValue("geometry", saveGeometry());
        settings.setValue("current", workspace_);
        for (auto it = states_.begin(); it != states_.end(); ++it) settings.setValue(QString("workspace%1").arg(it.key()), it.value());
    }

    std::uint32_t currentGizmoMode() const noexcept {
        if (tool_ == Tool::Move) return SAGE2_GIZMO_MODE_TRANSLATE;
        if (tool_ == Tool::Rotate) return SAGE2_GIZMO_MODE_ROTATE;
        if (tool_ == Tool::Scale) return SAGE2_GIZMO_MODE_SCALE;
        return SAGE2_GIZMO_MODE_NONE;
    }

    void syncViewportOverlay() {
        if (!session_ || !attached_) return;
        Sage2ViewportOverlay ov{};
        ov.selected_entity = (selected_ && !playing_) ? selected_ : SAGE2_INVALID_ENTITY;
        ov.gizmo_mode = (selected_ && !playing_) ? currentGizmoMode() : SAGE2_GIZMO_MODE_NONE;
        ov.hovered_axis = hoveredAxis_;
        ov.active_axis = activeAxis_;
        ov.show_outline = (selected_ && !playing_) ? 1u : 0u;
        ov.gizmo_scale = 1.0f;
        (void)session_->viewport.overlay_set(session_->engine, &ov);
    }

    void ensureHudFont() {
        if (hudFont_ != SAGE2_INVALID_FONT || !session_) return;
        std::vector<std::filesystem::path> candidates;
        if (!fontPath_.empty()) candidates.push_back(fontPath_);
        candidates.push_back(std::filesystem::path{SAGE2_SOURCE_DIR} / "vendor/Inter/docs/font-files/InterVariable.ttf");
        for (const auto& p : candidates) {
            if (std::filesystem::is_regular_file(p)) {
                const std::string s = p.string();
                if (session_->overlay.load_font_file(session_->engine,
                        {s.data(), static_cast<std::uint32_t>(s.size()), 0}, &hudFont_) == SAGE2_OK) {
                    console_->append(SAGE2_LOG_INFO, QString("Loaded GPU vector font: %1").arg(QString::fromStdString(p.filename().string())));
                    return;
                }
            }
        }
    }

    void refreshGpuHud() {
        if (!session_ || !attached_) return;
        (void)session_->overlay.clear(session_->engine);
        if (!hudEnabled_) return;
        ensureHudFont();
        if (hudFont_ == SAGE2_INVALID_FONT) return;

        Sage2AtmosphereSettings atmo{};
        (void)session_->atmosphere.settings_get(session_->engine, &atmo);
        const bool warm = (atmo.enabled != 0u && atmo.sun_elevation_deg < 10.0f);

        Sage2OverlayShape card{};
        card.type = SAGE2_OVERLAY_RECT;
        card.param0 = 10.0f;
        card.a[0] = 240.0f; card.a[1] = 52.0f;
        card.b[0] = 222.0f; card.b[1] = 34.0f;
        card.color[0] = 0.04f; card.color[1] = 0.06f; card.color[2] = 0.10f; card.color[3] = 0.82f;
        (void)session_->overlay.push_shape(session_->engine, &card);

        Sage2OverlayShape accent{};
        accent.type = SAGE2_OVERLAY_LINE;
        accent.param0 = 3.0f;
        accent.a[0] = 26.0f; accent.a[1] = 20.0f;
        accent.b[0] = 454.0f; accent.b[1] = 20.0f;
        accent.color[0] = warm ? 0.98f : 0.25f;
        accent.color[1] = warm ? 0.56f : 0.72f;
        accent.color[2] = warm ? 0.16f : 0.98f;
        accent.color[3] = 0.95f;
        (void)session_->overlay.push_shape(session_->engine, &accent);

        Sage2OverlayShape ring{};
        ring.type = SAGE2_OVERLAY_RING;
        ring.param0 = 2.0f;
        ring.a[0] = 40.0f; ring.a[1] = 44.0f;
        ring.b[0] = 8.0f; ring.b[1] = 8.0f;
        ring.color[0] = accent.color[0]; ring.color[1] = accent.color[1]; ring.color[2] = accent.color[2]; ring.color[3] = 0.95f;
        (void)session_->overlay.push_shape(session_->engine, &ring);

        const char* skyTag = atmo.enabled ? (warm ? "Physical Sky (Sunset)" : "Physical Sky (Day)") : "HDR Skybox";
        char line1[128], line2[128];
        std::snprintf(line1, sizeof(line1), "SAGE·LAB M4 · %s", skyTag);
        std::snprintf(line2, sizeof(line2), "Sun %.1f deg  |  Entities %zu  |  Vector HUD",
                      atmo.sun_elevation_deg, entities_.size());

        Sage2OverlayTextDesc td{};
        td.font = hudFont_;
        td.x = 58.0f; td.y = 28.0f; td.font_size_px = 18.0f;
        td.color[0] = 0.96f; td.color[1] = 0.98f; td.color[2] = 1.0f; td.color[3] = 1.0f;
        td.align = SAGE2_TEXT_ALIGN_LEFT;
        (void)session_->overlay.push_text(session_->engine, &td, {line1, static_cast<std::uint32_t>(std::strlen(line1)), 0});
        td.y = 54.0f; td.font_size_px = 14.0f;
        td.color[0] = 0.74f; td.color[1] = 0.82f; td.color[2] = 0.92f; td.color[3] = 0.95f;
        (void)session_->overlay.push_text(session_->engine, &td, {line2, static_cast<std::uint32_t>(std::strlen(line2)), 0});
    }

    Sage2Entity spawnSplineMesh(std::uint32_t extrudeKind) {
        if (!session_ || !attached_) return SAGE2_INVALID_ENTITY;
        const std::array<Sage2Vec3, 8> anchors{{
            { 2.5f, 0.20f,  0.0f},
            { 1.8f, 0.50f,  2.0f},
            { 0.0f, 0.80f,  2.5f},
            {-1.9f, 0.50f,  1.9f},
            {-2.5f, 0.20f,  0.0f},
            {-1.8f, 0.45f, -2.0f},
            { 0.0f, 0.90f, -2.4f},
            { 1.9f, 0.50f, -1.9f},
        }};
        Sage2SplineDesc sdesc{};
        sdesc.closed = 1u;
        sdesc.spacing = 0.16f;
        sdesc.auto_control_length = 0.35f;
        Sage2SplineId sp = SAGE2_INVALID_SPLINE;
        if (session_->spline.create_from_anchors(session_->engine, anchors.data(),
                static_cast<std::uint32_t>(anchors.size()), &sdesc, &sp) != SAGE2_OK) {
            console_->append(SAGE2_LOG_WARNING, "Failed to create RMF spline.");
            return SAGE2_INVALID_ENTITY;
        }
        ++splineSpawnCount_;
        const Sage2AssetGuid meshGuid = 0x534147454D341000ULL + static_cast<std::uint64_t>(splineSpawnCount_) * 2ULL;
        const Sage2AssetGuid matGuid = meshGuid + 1ULL;
        Sage2SplineExtrudeDesc ed{};
        ed.kind = extrudeKind;
        ed.radial_segments = 14u;
        ed.cap_ends = 0u;
        ed.width_or_radius = (extrudeKind == SAGE2_SPLINE_EXTRUDE_ROAD) ? 0.40f : 0.085f;
        ed.thickness = 0.12f;
        ed.uv_scale = 0.8f;

        Sage2AssetHandle meshH = SAGE2_INVALID_ASSET;
        if (session_->spline.create_mesh_asset(session_->engine, sp, meshGuid, &ed, &meshH) != SAGE2_OK) {
            (void)session_->spline.destroy(session_->engine, sp);
            console_->append(SAGE2_LOG_WARNING, "Failed to extrude spline mesh asset.");
            return SAGE2_INVALID_ENTITY;
        }
        (void)session_->spline.destroy(session_->engine, sp);

        Sage2AssetHandle matH = SAGE2_INVALID_ASSET;
        Sage2AssetData matData{sizeof(Sage2MaterialParams), 0x4D345350ULL};
        if (session_->core.asset_create(session_->engine, matGuid, SAGE2_ASSET_MATERIAL, &matData, &matH) == SAGE2_OK) {
            Sage2MaterialParams pbr{};
            if (extrudeKind == SAGE2_SPLINE_EXTRUDE_ROAD) {
                pbr = {{0.18f, 0.22f, 0.28f, 1.0f}, {0,0,0,0}, {0.10f, 0.12f, 0.16f, 2.2f}, 0.15f, 0.48f, 1.5f, SAGE2_MAT_FLAG_CHECKERED};
            } else {
                pbr = {{0.94f, 0.72f, 0.28f, 1.0f}, {0,0,0,0}, {0,0,0,0}, 0.94f, 0.12f, 1.5f, SAGE2_MAT_FLAG_DEFAULT};
            }
            (void)session_->lookdev.material_set(session_->engine, matH, &pbr);
        }

        Sage2Entity ent = SAGE2_INVALID_ENTITY;
        if (session_->core.entity_create(session_->engine, &ent) == SAGE2_OK) {
            Sage2Transform xf{{0.0f, extrudeKind == SAGE2_SPLINE_EXTRUDE_TUBE ? 0.34f : 0.0f, 0.0f}, {0,0,0,1}, {1,1,1}};
            (void)session_->core.transform_set(session_->engine, ent, &xf);
            Sage2Renderable rend{meshH, matH};
            (void)session_->core.renderable_set(session_->engine, ent, &rend);
            names_[ent] = extrudeKind == SAGE2_SPLINE_EXTRUDE_ROAD
                ? QString("RMF Spline Track #%1").arg(splineSpawnCount_)
                : QString("RMF Spline Tube #%1").arg(splineSpawnCount_);
            snapshots();
            select(ent);
            refreshGpuHud();
            console_->append(SAGE2_LOG_INFO, QString("Spawned %1 via C11 Sage2SplineApi → SAH BVH").arg(names_[ent]));
        }
        return ent;
    }

    // ---------------------------------------------------------------- tools
    void setTool(Tool tool) {
        if (tool == Tool::Brush && workspace_ != Sculpt) tool = Tool::Select;
        tool_ = tool;
        for (std::size_t i = 0; i < railButtons_.size(); ++i)
            if (railButtons_[i]) railButtons_[i]->setChecked(i == static_cast<std::size_t>(tool));
        syncViewportOverlay();
        if (!status_) return;
        switch (tool) {
        case Tool::Select: status_->setText("Select · click entities in viewport or Outliner · Esc clears selection"); break;
        case Tool::Move: status_->setText("Move · drag RGB 3D gizmo arrows in viewport or arrow keys nudge"); break;
        case Tool::Rotate: status_->setText("Rotate · arrow keys spin about Z in 5° steps (Shift 15°)"); break;
        case Tool::Scale: status_->setText("Scale · Up/Down scale uniformly (Shift ×5)"); break;
        case Tool::Brush: status_->setText(QString("Sculpt · %1 brush").arg(shelf_->state().brush)); break;
        }
    }

    void nudge(int dx, int dy, bool coarse) {
        auto view = cached(selected_);
        if (!view) return;
        commitEdit();
        auto t = view->transform;
        QString text;
        if (tool_ == Tool::Move || tool_ == Tool::Select) {
            const double step = coarse ? 0.25 : 0.05;
            t.position.x += dx * step;
            t.position.y += dy * step;
            text = "Move";
        } else if (tool_ == Tool::Rotate) {
            auto euler = toEuler(t.rotation);
            euler[2] += (dx - dy) * (coarse ? 15.0 : 5.0);
            t.rotation = fromEuler(euler);
            text = "Rotate";
        } else if (tool_ == Tool::Scale) {
            const float factor = 1.0f + (dy + dx) * (coarse ? 0.25f : 0.05f);
            t.scale = {t.scale.x * factor, t.scale.y * factor, t.scale.z * factor};
            text = "Scale";
        } else {
            return;
        }
        undo_.push(new TransformCommand(*this, selected_, view->transform, t, text));
        applyTransform(selected_, t);
    }

    // ------------------------------------------------------------ selection
    void showEntityInInspector(const EntityView& view) {
        Sage2MaterialParams mat{};
        const Sage2MaterialParams* ptr = nullptr;
        if (view.hasRenderable && attached_ &&
            session_->lookdev.material_get(session_->engine, view.renderable.material, &mat) == SAGE2_OK) {
            ptr = &mat;
        }
        inspector_->showEntity(view, assets_, ptr);
    }

    void select(Sage2Entity entity) {
        commitEdit();
        selected_ = entity;
        selectedAsset_ = 0;
        hoveredAxis_ = SAGE2_GIZMO_AXIS_NONE;
        activeAxis_ = SAGE2_GIZMO_AXIS_NONE;
        outliner_->select(entity);
        if (auto view = cached(entity)) showEntityInInspector(*view);
        else inspector_->clear();
        syncViewportOverlay();
    }

    void selectAsset(Sage2AssetGuid guid) {
        commitEdit();
        for (const auto& a : assets_) {
            if (a.info.guid != guid) continue;
            selected_ = 0;
            selectedAsset_ = guid;
            outliner_->select(0);
            QStringList users;
            for (const auto& e : entities_)
                if (e.hasRenderable && (e.renderable.mesh == a.info.handle || e.renderable.material == a.info.handle)) users << e.name;
            inspector_->showAsset(a, users);
        }
    }

    EntityView* cached(Sage2Entity entity) {
        for (auto& e : entities_) if (e.id == entity) return &e;
        return nullptr;
    }

    // ------------------------------------------------------- engine edits
    void applyTransform(Sage2Entity entity, const Pose& t) {
        if (session_->world.entity_transform_set(session_->engine, entity, &t) != SAGE2_OK) {
            console_->append(SAGE2_LOG_WARNING, QString("Entity #%1 no longer exists; transform not applied.").arg(entity));
            return;
        }
        if (auto view = cached(entity)) view->transform = t;
        if (entity == selected_) inspector_->updateTransform(t);
    }

    void applyRenderable(Sage2Entity entity, const Sage2Renderable& r) {
        if (session_->core.renderable_set(session_->engine, entity, &r) != SAGE2_OK) {
            console_->append(SAGE2_LOG_WARNING, QString("Renderable for entity #%1 was rejected by the engine.").arg(entity));
            return;
        }
        snapshots();
    }

    void applyName(Sage2Entity entity, const QString& name) {
        names_[entity] = name;
        if (auto view = cached(entity)) view->name = name;
        outliner_->setEntities(entities_, selected_);
        if (entity == selected_) if (auto view = cached(entity)) showEntityInInspector(*view);
    }

    void rename(Sage2Entity entity, QString name) {
        const auto old = names_.value(entity);
        if (name.isEmpty() || name == old) return;
        // Deferred: the outliner may be inside its own itemChanged signal.
        QTimer::singleShot(0, this, [this, entity, old, name] { undo_.push(new RenameCommand(*this, entity, old, name)); });
    }

    void editTransform(Sage2Entity entity, const Pose& t) {
        auto view = cached(entity);
        if (!view) return;
        if (!edit_.active || edit_.entity != entity) {
            commitEdit();
            edit_ = {entity, view->transform, true};
        }
        if (session_->world.entity_transform_set(session_->engine, entity, &t) == SAGE2_OK) view->transform = t;
    }

    void commitEdit() {
        if (!edit_.active) return;
        edit_.active = false;
        auto view = cached(edit_.entity);
        if (view && !same(view->transform, edit_.before))
            undo_.push(new TransformCommand(*this, edit_.entity, edit_.before, view->transform, "Edit transform"));
    }

    // Where a new entity goes in an open world: on whatever the view centre looks at, else 10 m ahead.
    std::optional<Sage2WorldPosition> placement() const {
        Sage2WorldPosition eye{}; Sage2Camera lens{};
        if (!worldPose(eye, lens)) return {};
        Sage2WorldPickResult hit{};
        if (session_->viewport.pick_ray_world(session_->engine, 0.5f, 0.5f, 1.0f, &hit) == SAGE2_OK && hit.hit != SAGE2_PICK_NOTHING && hit.distance < 500.0f) return hit.position;
        const auto a = worldAxes(lens);
        return Sage2WorldPosition{eye.x + a.fx * 10.0, eye.y + a.fy * 10.0, eye.z + a.fz * 10.0};
    }

    void addEntity(bool renderable) {
        if (!attached_) return;
        commitEdit();
        Sage2Entity entity{};
        if (session_->core.entity_create(session_->engine, &entity) != SAGE2_OK) {
            console_->append(SAGE2_LOG_ERROR, "Entity capacity reached; cannot add another entity.");
            return;
        }
        ++created_;
        if (renderable) {
            Pose t{};
            t.rotation.w = 1.0f;
            t.position = {-0.55 + 0.2 * (created_ % 6), 0.45, 0.5};
            t.scale = {0.35f, 0.35f, 1.0f};
            if (const auto at = placement()) { t.position = *at; t.position.y += 0.5; t.scale = {1, 1, 1}; }
            session_->world.entity_transform_set(session_->engine, entity, &t);
            Sage2Renderable r{};
            for (const auto& a : assets_) {
                if (a.info.type == SAGE2_ASSET_MESH && !r.mesh) r.mesh = a.info.handle;
                if (a.info.type == SAGE2_ASSET_MATERIAL && !r.material) r.material = a.info.handle;
            }
            session_->core.renderable_set(session_->engine, entity, &r);
        }
        names_[entity] = renderable ? QString("Triangle %1").arg(created_) : QString("Entity %1").arg(created_);
        console_->append(SAGE2_LOG_INFO, QString("Created %1 (#%2)").arg(names_[entity]).arg(entity));
        snapshots();
        select(entity);
    }

    void duplicateSelected() {
        auto view = cached(selected_);
        if (!view) return;
        commitEdit();
        const auto source = *view;
        Sage2Entity entity{};
        if (session_->core.entity_create(session_->engine, &entity) != SAGE2_OK) return;
        auto t = source.transform;
        t.position.x += 0.1;
        t.position.y -= 0.1;
        session_->world.entity_transform_set(session_->engine, entity, &t);
        if (source.hasRenderable) session_->core.renderable_set(session_->engine, entity, &source.renderable);
        names_[entity] = source.name + " Copy";
        console_->append(SAGE2_LOG_INFO, QString("Duplicated %1 → %2").arg(source.name, names_[entity]));
        snapshots();
        select(entity);
    }

    void removeSelected() {
        if (!selected_) return;
        commitEdit();
        const auto name = names_.value(selected_);
        const auto result=imports_.contains(selected_) ? session_->scene.unload(session_->engine,selected_)
                                                      : session_->core.entity_destroy(session_->engine,selected_);
        if (result!=SAGE2_OK) return;
        imports_.remove(selected_);
        console_->append(SAGE2_LOG_INFO, QString("Deleted %1 · entity deletion is not undoable yet").arg(name));
        selected_ = 0;
        snapshots();
        inspector_->clear();
    }

    // -------------------------------------------------------- engine sync
    static void SAGE2_CDECL engine_log(void* user, Sage2LogLevel level, Sage2StringView text) noexcept {
        auto& lab = *static_cast<Lab*>(user);
        lab.console_->append(level, QString::fromUtf8(text.data, static_cast<qsizetype>(text.len)));
        Session::log(nullptr, level, text);
    }

    QString assetName(const Sage2AssetInfo& a) const {
        // Display names are editor metadata. M2 moves them into the SQLite
        // asset database; until then the demo GUIDs get readable labels.
        switch (a.guid) {
        case 0x5341474532000001: return "Triangle";
        case 0x5341474532000002: return "White 1×1";
        case 0x5341474532000003: return "Gradient Unlit";
        case 0x5341474532000004: return "Gradient";
        case 0x5341474532000005: return "Gradient Shadow";
        case 0x534147454D310001: return "Studio Floor";
        case 0x534147454D310002: return "UV Sphere";
        case 0x534147454D310003: return "Emitter Box";
        case 0x534147454D310004: return "Hero glTF Mesh";
        case 0x534147454D31000A: return "Hero Satin Gold";
        case 0x534147454D31000B: return "Studio Matte";
        case 0x534147454D31000C: return "Brushed Chrome";
        case 0x534147454D31000D: return "Terracotta Clay";
        case 0x534147454D31000E: return "Warm Key Softbox";
        case 0x534147454D31000F: return "Cool Rim Panel";
        default: return QString("%1 %2").arg(typeName(a.type)).arg(a.guid & 0xffff, 4, 16, QChar('0'));
        }
    }

    void snapshots() {
        auto& s = *session_;
        std::uint32_t count{};
        s.check(s.graphics.asset_items(s.engine, nullptr, 0, &count), "Qt asset count");
        std::vector<Sage2AssetInfo> records(count);
        s.check(s.graphics.asset_items(s.engine, records.data(), count, &count), "Qt asset snapshot");
        s.check(s.graphics.scene_items(s.engine, nullptr, 0, &count), "Qt scene count");
        std::vector<Sage2SceneItem> items(count);
        s.check(s.graphics.scene_items(s.engine, items.data(), count, &count), "Qt scene snapshot");

        std::uint32_t hierarchyCount{};
        s.check(s.scene.nodes(s.engine,SAGE2_INVALID_ENTITY,nullptr,0,&hierarchyCount), "scene hierarchy count");
        std::vector<Sage2SceneNode> hierarchy(hierarchyCount);
        s.check(s.scene.nodes(s.engine,SAGE2_INVALID_ENTITY,hierarchy.data(),hierarchyCount,&hierarchyCount), "scene hierarchy");
        QHash<Sage2Entity,Sage2Entity> parents;
        for (const auto& node : hierarchy) parents.insert(node.entity,node.parent);
        entities_.clear();
        for (const auto& item : items) {
            if (!names_.contains(item.entity)) {
                const auto z = item.transform.position.z;
                names_[item.entity] = item.has_renderable && z == .75f ? QString("Near Triangle")
                                    : item.has_renderable && z == .25f ? QString("Far Triangle")
                                    : QString("Entity %1").arg(++created_);
            }
            Pose pose{};
            s.check(s.world.entity_transform_get(s.engine, item.entity, &pose), "entity pose");
            EntityView view{item.entity, names_[item.entity], pose, item.has_renderable != 0, item.renderable,
                            parents.value(item.entity,SAGE2_INVALID_ENTITY),{}};
            std::uint32_t metadataSize{};
            if (s.scene.metadata_read(s.engine,item.entity,nullptr,0,&metadataSize)==SAGE2_OK && metadataSize>0) {
                QByteArray bytes(static_cast<qsizetype>(metadataSize),'\0');
                if (s.scene.metadata_read(s.engine,item.entity,bytes.data(),metadataSize,&metadataSize)==SAGE2_OK) {
                    bytes.chop(1); view.metadata=QJsonDocument::fromJson(bytes).object();
                }
            }
            entities_.push_back(std::move(view));
        }
        assets_.clear();
        for (const auto& r : records) {
            AssetView a{r, assetName(r), 0};
            for (const auto& e : entities_)
                if (e.hasRenderable && (e.renderable.mesh == r.handle || e.renderable.material == r.handle)) ++a.users;
            assets_.push_back(a);
        }
        if (!selected_ && !selectedAsset_ && !entities_.empty()) selected_ = entities_.front().id;
        outliner_->setEntities(entities_, selected_);
        content_->setAssets(assets_);
        library_->setAssets(assets_);
        if (selectedAsset_) selectAsset(selectedAsset_);
        else if (auto view = cached(selected_)) showEntityInInspector(*view);
        else { selected_ = 0; inspector_->clear(); }
        if (attached_) {
            Sage2RenderSettings rs{};
            if (session_->lookdev.settings_get(session_->engine, &rs) == SAGE2_OK) renderSettings_->setSettings(rs);
            Sage2PostSettings ps{};
            if (session_->lookdev.post_get(session_->engine, &ps) == SAGE2_OK) renderSettings_->setPostSettings(ps);
        }
    }

    void moveCameraKey(int key) {
        if (!attached_) return;
        Sage2Camera cam{};
        if (session_->lookdev.camera_get(session_->engine, &cam) != SAGE2_OK) return;
        const float yaw = cam.yaw_deg * 0.0174532925f;
        const float pitch = cam.pitch_deg * 0.0174532925f;
        const float fx = std::sin(yaw) * std::cos(pitch), fy = std::sin(pitch), fz = -std::cos(yaw) * std::cos(pitch);
        const float rx = std::cos(yaw), rz = std::sin(yaw);
        constexpr float step = 0.15f;
        if (key == Qt::Key_W) { cam.position.x += fx * step; cam.position.y += fy * step; cam.position.z += fz * step; }
        else if (key == Qt::Key_S) { cam.position.x -= fx * step; cam.position.y -= fy * step; cam.position.z -= fz * step; }
        else if (key == Qt::Key_D) { cam.position.x += rx * step; cam.position.z += rz * step; }
        else if (key == Qt::Key_A) { cam.position.x -= rx * step; cam.position.z -= rz * step; }
        else if (key == Qt::Key_E) { cam.position.y += step; }
        else if (key == Qt::Key_Q) { cam.position.y -= step; }
        else return;
        (void)session_->lookdev.camera_set(session_->engine, &cam);
    }

    void loadShowcaseScene() {
        if (!attached_) return;
        const std::string gp = gltfPath_.empty() ? std::string{} : gltfPath_.string();
        const std::string hp = hdrPath_.empty() ? std::string{} : hdrPath_.string();
        const Sage2StringView gv{gp.empty() ? nullptr : gp.data(), static_cast<std::uint32_t>(gp.size()), 0};
        const Sage2StringView hv{hp.empty() ? nullptr : hp.data(), static_cast<std::uint32_t>(hp.size()), 0};
        if (session_->lookdev.load_showcase(session_->engine, gv, hv) != SAGE2_OK) {
            console_->append(SAGE2_LOG_ERROR, "Failed to load M1 showcase scene.");
            return;
        }
        names_.clear();
        selected_ = 0;
        snapshots();
        const QStringList labels{"Studio Floor", "Hero Subject", "Chrome Sphere", "Clay Sphere", "Glass Sphere", "Warm Key Light", "Cool Rim Light"};
        for (std::size_t i = 0; i < entities_.size() && i < static_cast<std::size_t>(labels.size()); ++i) {
            names_[entities_[i].id] = labels[static_cast<int>(i)];
            entities_[i].name = labels[static_cast<int>(i)];
        }
        outliner_->setEntities(entities_, selected_);
        if (auto v = cached(selected_)) showEntityInInspector(*v);
        console_->append(SAGE2_LOG_INFO, "Loaded Look-Dev Showcase (Vulkan 1.3+ Compute Path Tracer · Glass & Checkerboard).");
    }

    void loadGlassDragonShowcase() {
        if (!attached_) return;
        const std::filesystem::path srcRoot{SAGE2_SOURCE_DIR};
        const std::filesystem::path dragonObj = srcRoot / "reference/Ray-Tracing/Assets/Graphics/Dragon_80K.obj";
        const std::filesystem::path skyHdr = hdrPath_.empty()
            ? (srcRoot / "reference/Laura/SampleModels/kloofendal_48d_partly_cloudy_puresky_4k.hdr")
            : hdrPath_;
        const std::string dp = std::filesystem::exists(dragonObj) ? dragonObj.string() : std::string{};
        const std::string hp = std::filesystem::exists(skyHdr) ? skyHdr.string() : std::string{};
        const Sage2StringView dv{dp.empty() ? nullptr : dp.data(), static_cast<std::uint32_t>(dp.size()), 0};
        const Sage2StringView hv{hp.empty() ? nullptr : hp.data(), static_cast<std::uint32_t>(hp.size()), 0};
        if (session_->lookdev.load_showcase(session_->engine, dv, hv) != SAGE2_OK) {
            console_->append(SAGE2_LOG_ERROR, "Failed to load Glass Dragon showcase.");
            return;
        }
        names_.clear();
        selected_ = 0;
        snapshots();
        // Configure Dragon_80K hero material deterministically via its AssetGUID as Beer-Lambert Emerald Glass.
        constexpr Sage2AssetGuid kHeroMatGuid = (0x534147454D310000ULL + 4ULL) ^ 0xA5A5000000000001ULL;
        Sage2AssetHandle heroMat{};
        if (session_->core.asset_find(session_->engine, kHeroMatGuid, SAGE2_ASSET_MATERIAL, &heroMat) == SAGE2_OK) {
            Sage2MaterialParams glass{};
            glass.base_color[0] = 0.96f; glass.base_color[1] = 1.0f; glass.base_color[2] = 0.98f; glass.base_color[3] = 1.0f;
            glass.absorption[0] = 0.85f; glass.absorption[1] = 0.14f; glass.absorption[2] = 0.28f; glass.absorption[3] = 3.0f;
            glass.metallic = 0.0f;
            glass.roughness = 0.02f;
            glass.ior = 1.52f;
            glass.flags = SAGE2_MAT_FLAG_GLASS;
            (void)session_->lookdev.material_set(session_->engine, heroMat, &glass);
            Sage2RenderSettings rs{};
            if (session_->lookdev.settings_get(session_->engine, &rs) == SAGE2_OK) {
                rs.bounces_per_ray = 10;
                rs.rays_per_pixel = 4;
                (void)session_->lookdev.settings_set(session_->engine, &rs);
            }
            for (auto& e : entities_) {
                if (e.hasRenderable && e.renderable.material == heroMat) {
                    // Rotate Dragon ~65 deg around Y so its profile faces the camera clearly.
                    auto xf = e.transform;
                    xf.rotation = {0.0f, 0.5373f, 0.0f, 0.8434f};
                    (void)session_->world.entity_transform_set(session_->engine, e.id, &xf);
                    e.transform = xf;
                    names_[e.id] = "Glass Dragon (80K OBJ)";
                    e.name = "Glass Dragon (80K OBJ)";
                    break;
                }
            }
        }
        outliner_->setEntities(entities_, selected_);
        if (auto v = cached(selected_)) showEntityInInspector(*v);
        console_->append(SAGE2_LOG_INFO, "Loaded Glass Dragon showcase (Dragon_80K.obj + Beer-Lambert refraction + Checkerboard floor).");
    }

    // ------------------------------------------------------ streamed world
    // The camera lives in the engine as doubles; the editor always edits that
    // value, never the float copy the scene viewport uses.
    void connectWorldPanels() {
        const auto file = m8Test_ ? std::filesystem::absolute(captures_) / "editor.sage2world"
                                  : std::filesystem::path{SAGE2_SOURCE_DIR} / "build/sagelab.sage2world";
        worldPanel_->setPath(QString::fromStdString(file.string()));
        worldPanel_->open = [this](const QString& path) { openWorld(path); };
        worldPanel_->cook = [this](const QString& path, quint64 seed) { cookWorld(path, seed); };
        worldPanel_->close = [this] { closeWorld(); };
        worldPanel_->teleport = [this](int station) { visitStation(static_cast<std::size_t>(station)); };
        worldPanel_->goTo = [this](double x, double y, double z) {
            Sage2WorldPosition eye{}; Sage2Camera lens{};
            if (worldPose(eye, lens)) setWorldPose({x, y, z}, lens);
        };
        worldPanel_->flySpeedChanged = [this](double v) { flySpeed_ = v; };
        worldPanel_->stayAboveGround = [this](bool on) { stayAboveGround_ = on; };
        worldPanel_->rtToggled = [this](bool on) { renderSettings_->lightingRtToggled(on); };
        worldPanel_->settingsChanged = [this](const Sage2WorldSettings& s) { applyWorldSettings(s); };
        worldPanel_->resetSettings = [this] { if (worldOpen_) { applyWorldSettings(worldDefaults_); worldPanel_->setSettings(worldDefaults_); } };
        worldPanel_->applyBrush = [this] { if (const auto at = worldRay(0.5, 0.5, 1.0)) applyWorldBrush(*at); };
        worldPanel_->brushChanged = [this] { poseDirty_ = true; };
        worldPanel_->armed = [this](bool on) { armWorldBrush(on); };
        connectEffects();
        // Deferred: the click comes from a button inside the list this rebuilds.
        worldPanel_->removeOverride = [this](quint64 key) { QTimer::singleShot(0, this, [this, key] { removeWorldOverride(key); }); };
        worldPanel_->clearOverrides = [this] { clearWorldOverrides(); };
        worldPanel_->visitOverride = [this](quint64 key) {
            for (const auto& o : worldLayers_.value(worldFile_))
                if (o.view.key == key) lookAtWorld(o.view.desc.center.x, o.view.desc.center.z, static_cast<double>(o.view.desc.radius_m));
        };
        worldStream_->clickChanged = [this](WorldMap::Click click) { worldMapClick_ = click; armWorldBrush(click == WorldMap::Click::Brush); };
        auto map = worldStream_->map();
        map->sample = [this](double x, double z, Sage2WorldSurfaceSample& out) { return sampleWorld(x, z, out); };
        map->teleport = [this](double x, double z) {
            Sage2WorldPosition eye{}; Sage2Camera lens{}; Sage2WorldSurfaceSample here{}, there{};
            if (!worldPose(eye, lens) || !sampleWorld(eye.x, eye.z, here) || !sampleWorld(x, z, there)) return;
            // Keep the height above ground, so a walk stays a walk and an overview an overview.
            const double floor = std::max(there.height, 0.0);
            setWorldPose({x, floor + std::clamp(eye.y - std::max(here.height, 0.0), 2.0, 2000.0), z}, lens);
        };
        map->brush = [this](double x, double z) {
            Sage2WorldSurfaceSample s{};
            if (sampleWorld(x, z, s)) applyWorldBrush({x, s.height, z});
        };
        map->addFocus = [this](double x, double z) {
            Sage2WorldSurfaceSample s{};
            if (foci_.size() >= SAGE2_WORLD_MAX_FOCI || !sampleWorld(x, z, s)) return;
            foci_.push_back({x, s.height + 2.0, z});
            syncFoci();
        };
        map->removeFocus = [this](int i) { foci_.erase(foci_.begin() + i); syncFoci(); };
    }

    static Sage2StringView utf8(const QByteArray& b) { return {b.constData(), static_cast<std::uint32_t>(b.size()), 0}; }

    void worldFailure(const QString& text) {
        const auto detail = QString::fromUtf8(session_->info().diagnostic);
        console_->append(SAGE2_LOG_ERROR, detail.isEmpty() ? text : text + " " + detail);
        worldPanel_->setState(worldOpen_, false, WorldPanel::Tone::Error, text);
    }

    void cookWorld(QString path, quint64 seed) {
        if (!attached_ || path.isEmpty()) return;
        if (playing_) { worldPanel_->setState(worldOpen_, false, WorldPanel::Tone::Error, "Stop Play mode before cooking a world."); return; }
        // Cooking replaces its target, so it only ever writes files that look like worlds.
        if (!path.endsWith(".sage2world")) { path += ".sage2world"; worldPanel_->setPath(path); }
        if (worldOpen_) closeWorld();
        worldPanel_->setState(false, true, WorldPanel::Tone::Busy, lastCookSeconds_ > 0
            ? QString("Cooking the world. The editor is paused until it finishes; the last cook took %1 s.").arg(lastCookSeconds_, 0, 'f', 0)
            : QString("Cooking the world. The editor is paused until it finishes, which can take half a minute."));
        status_->setText("Cooking the world, the editor is paused");
        workspaces_->setEnabled(false);
        // The cook blocks this thread, so let the notice reach the screen first.
        QTimer::singleShot(80, this, [this, path, seed] {
            workspaces_->setEnabled(true);
            if (!session_) return;
            QApplication::setOverrideCursor(Qt::WaitCursor);
            std::error_code ignored;
            const auto bytes = path.toUtf8();
            std::filesystem::create_directories(std::filesystem::path{path.toStdString()}.parent_path(), ignored);
            const Sage2WorldCookDesc desc{seed, 0, 0, {}};
            cooked_ = {};
            const auto result = session_->world.cook(session_->engine, utf8(bytes), &desc, &cooked_);
            QApplication::restoreOverrideCursor();
            if (result != SAGE2_OK) { status_->setText("Cook failed"); worldFailure(QString("Cook failed. Check that %1 can be written.").arg(QFileInfo(path).absolutePath())); return; }
            lastCookSeconds_ = cooked_.seconds;
            const auto summary = QString("Cooked %1 nodes and %2 M triangles into %3 MiB in %4 s.").arg(grouped(cooked_.nodes))
                .arg(static_cast<double>(cooked_.triangles) / 1e6, 0, 'f', 1).arg(grouped(static_cast<double>(cooked_.file_bytes) / 1048576.0)).arg(cooked_.seconds, 0, 'f', 1);
            console_->append(SAGE2_LOG_INFO, summary);
            status_->setText(summary);
            openWorld(path, summary);
        });
    }

    void openWorld(const QString& path, const QString& summary = {}) {
        if (!attached_) return;
        if (playing_) { worldPanel_->setState(worldOpen_, false, WorldPanel::Tone::Error, "Stop Play mode before opening a world."); return; }
        if (worldOpen_) closeWorld();
        Sage2RenderSettings rs{};
        (void)session_->lookdev.settings_get(session_->engine, &rs);
        sceneRenderMode_ = rs.render_mode;
        (void)session_->lookdev.camera_get(session_->engine, &sceneCamera_);
        worldPanel_->setPath(path);
        if (session_->world.open(session_->engine, utf8(path.toUtf8())) != SAGE2_OK) {
            worldFailure(QFileInfo(path).isFile() ? "This file is damaged or was cooked by another engine version. Cook it again." : "There is no world at this path yet. Cook one.");
            return;
        }
        worldOpen_ = true;
        worldFile_ = QFileInfo(path).absoluteFilePath();
        foci_.clear();
        (void)session_->world.settings_get(session_->engine, &worldDefaults_);
        if (worldSettings_) (void)session_->world.settings_set(session_->engine, &*worldSettings_);
        worldPanel_->setSettings(worldSettings_.value_or(worldDefaults_));
        loadWorldLayer(worldFile_);
        for (auto& o : worldLayers_[worldFile_]) (void)session_->world.override_add(session_->engine, &o.view.desc, &o.engineId);
        const bool rt = (session_->lookdev.settings_get(session_->engine, &rs) == SAGE2_OK) && rs.render_mode == SAGE2_RENDER_MODE_HYBRID_RT_ON;
        renderSettings_->setSettings(rs);
        worldPanel_->setRt(rt);
        std::uint32_t count{};
        (void)session_->world.nodes_snapshot(session_->engine, nullptr, 0, &count);
        worldNodes_.resize(count);
        (void)session_->world.nodes_snapshot(session_->engine, worldNodes_.data(), count, &count);
        QPolygonF route;
        for (double x = 0.0; x <= 10000.0; x += 50.0)
            if (Sage2WorldPosition p{}; session_->world.route_point(session_->engine, x, &p) == SAGE2_OK) route << QPointF(p.x, p.z);
        worldStream_->setOpen(true);
        worldStream_->map()->begin(worldNodes_, std::move(route));
        worldStream_->map()->setFoci({});
        worldPanel_->setState(true, false, WorldPanel::Tone::Ok, summary.isEmpty()
            ? QString("Streaming %1 nodes from %2 MiB on disk.").arg(grouped(count), grouped(static_cast<double>(QFileInfo(path).size()) / 1048576.0)) : summary);
        syncWorldOverrides();
        flyClock_.start();
        worldClock_.start();
        poseAt_ = statsAt_ = nodesAt_ = 0;
        poseDirty_ = true;
        visitStation(SAGE2_BIOME_COAST);
        console_->append(SAGE2_LOG_INFO, QString("Opened world %1").arg(path));
    }

    void closeWorld() {
        if (!worldOpen_) return;
        (void)session_->world.close(session_->engine);
        worldOpen_ = false;
        for (auto& o : worldLayers_[worldFile_]) o.engineId = 0;
        foci_.clear();
        flyKeys_.clear();
        armWorldBrush(false);
        // Hand the viewport back exactly as the scene left it.
        Sage2RenderSettings rs{};
        if (session_->lookdev.settings_get(session_->engine, &rs) == SAGE2_OK) {
            rs.render_mode = sceneRenderMode_;
            (void)session_->lookdev.settings_set(session_->engine, &rs);
            renderSettings_->setSettings(rs);
        }
        (void)session_->lookdev.camera_set(session_->engine, &sceneCamera_);
        worldStream_->setOpen(false);
        worldStream_->map()->reset();
        worldPanel_->setState(false, false, WorldPanel::Tone::Idle, "World closed. Its overrides are saved beside the file.");
        crumb_->setText(QString("<span style='color:#d9dbe1; font-weight:600'>%1</span>").arg(sceneTitle().toHtmlEscaped()));
        console_->append(SAGE2_LOG_INFO, "Closed the streamed world");
    }

    bool sampleWorld(double x, double z, Sage2WorldSurfaceSample& out) const {
        const Sage2WorldPosition p{x, 5000.0, z};
        return worldOpen_ && session_->world.sample_surface(session_->engine, &p, &out) == SAGE2_OK;
    }

    bool worldPose(Sage2WorldPosition& eye, Sage2Camera& lens) const {
        Sage2WorldPosition origin{};
        return worldOpen_ && session_->world.camera_get(session_->engine, &eye, &origin) == SAGE2_OK &&
               session_->lookdev.camera_get(session_->engine, &lens) == SAGE2_OK;
    }

    void setWorldPose(const Sage2WorldPosition& eye, const Sage2Camera& lens) {
        if (session_->world.camera_set(session_->engine, &eye, &lens) != SAGE2_OK) console_->append(SAGE2_LOG_WARNING, "The engine rejected this camera position.");
    }

    void visitStation(std::size_t i) {
        const auto& s = worldStations[i];
        Sage2WorldSurfaceSample ground{};
        if (!sampleWorld(s.x, s.z, ground)) return;
        Sage2Camera lens{};
        (void)session_->lookdev.camera_get(session_->engine, &lens);
        lens.yaw_deg = s.yaw; lens.pitch_deg = s.pitch; lens.fov_y_deg = 62.0f;
        lens.near_plane = 0.1f; lens.far_plane = 14000.0f; lens.aperture_fstop = 16.0f; lens.focus_distance_m = 20.0f;
        setWorldPose({s.x, ground.height + s.height, s.z}, lens);
        status_->setText(QString("%1 · hold the right mouse button and use W A S D to fly").arg(s.name));
    }

    void lookAtWorld(double x, double z, double radius) {
        Sage2WorldPosition eye{}; Sage2Camera lens{}; Sage2WorldSurfaceSample target{}, stand{};
        const double back = std::max(20.0, radius * 1.8);
        if (!worldPose(eye, lens) || !sampleWorld(x, z, target) || !sampleWorld(x, z + back, stand)) return;
        const double y = std::max({target.height, stand.height, 0.0}) + back * 0.5;
        lens.yaw_deg = 0.0f;
        lens.pitch_deg = static_cast<float>(std::atan2(target.height - y, back) * 57.29577951308232);
        setWorldPose({x, y, z + back}, lens);
    }

    struct WorldAxes { double fx, fy, fz, rx, rz; };
    static WorldAxes worldAxes(const Sage2Camera& lens) {
        const double yaw = static_cast<double>(lens.yaw_deg) * 0.017453292519943295, pitch = static_cast<double>(lens.pitch_deg) * 0.017453292519943295;
        return {std::sin(yaw) * std::cos(pitch), std::sin(pitch), -std::cos(yaw) * std::cos(pitch), std::cos(yaw), std::sin(yaw)};
    }

    void moveWorldCamera(double forward, double right, double up) {
        Sage2WorldPosition eye{}; Sage2Camera lens{};
        if (!worldPose(eye, lens)) return;
        const auto a = worldAxes(lens);
        eye.x += a.fx * forward + a.rx * right;
        eye.y += a.fy * forward + up;
        eye.z += a.fz * forward + a.rz * right;
        Sage2WorldSurfaceSample s{};
        if (stayAboveGround_ && sampleWorld(eye.x, eye.z, s)) eye.y = std::max(eye.y, s.height + 1.7);
        setWorldPose(eye, lens);
    }

    void dragWorldCamera(Qt::MouseButton button, double dx, double dy) {
        Sage2WorldPosition eye{}; Sage2Camera lens{};
        if (!worldPose(eye, lens)) return;
        if (button == Qt::RightButton) {
            lens.yaw_deg = static_cast<float>(std::remainder(static_cast<double>(lens.yaw_deg) + dx * 0.2, 360.0));
            lens.pitch_deg = static_cast<float>(std::clamp(static_cast<double>(lens.pitch_deg) - dy * 0.2, -88.0, 88.0));
            setWorldPose(eye, lens);
        } else if (button == Qt::MiddleButton) {
            Sage2WorldSurfaceSample s{};
            const double metres = sampleWorld(eye.x, eye.z, s) ? std::clamp((eye.y - s.height) * 0.0025, 0.01, 4.0) : 0.05;
            moveWorldCamera(0.0, -dx * metres, dy * metres);
        }
    }

    void dollyWorldCamera(double notches) {
        if (!rightMouseHeld_) { moveWorldCamera(notches * flySpeed_ * 0.25, 0.0, 0.0); return; }
        flySpeed_ = std::clamp(flySpeed_ * std::pow(1.2, notches), 2.0, 400.0);
        worldPanel_->setFlySpeed(flySpeed_);
        status_->setText(QString("Fly speed %1 m/s").arg(flySpeed_, 0, 'f', 0));
    }

    void flyWorldCamera() {
        const double dt = std::min(static_cast<double>(flyClock_.nsecsElapsed()) * 1e-9, 0.1);
        flyClock_.restart();
        if (flyKeys_.isEmpty()) return;
        auto axis = [this](int plus, int minus) { return (flyKeys_.contains(plus) ? 1.0 : 0.0) - (flyKeys_.contains(minus) ? 1.0 : 0.0); };
        const double step = flySpeed_ * dt * (flyKeys_.contains(Qt::Key_Shift) ? 8.0 : 1.0);
        moveWorldCamera(axis(Qt::Key_W, Qt::Key_S) * step, axis(Qt::Key_D, Qt::Key_A) * step, axis(Qt::Key_E, Qt::Key_Q) * step);
    }

    // First terrain hit along a viewport ray, up to 8 km away. Steps follow the clearance below the ray.
    std::optional<Sage2WorldPosition> worldRay(double nx, double ny, double aspect) const {
        Sage2WorldPosition eye{}; Sage2Camera lens{};
        if (!worldPose(eye, lens)) return {};
        const auto a = worldAxes(lens);
        const double t = std::tan(static_cast<double>(lens.fov_y_deg) * 0.008726646259971648), u = (nx * 2.0 - 1.0) * t * aspect, v = (1.0 - ny * 2.0) * t;
        const double ux = a.rz * -a.fy, uy = a.rx * -a.fz + a.rz * a.fx, uz = a.rx * a.fy; // right x forward
        double dx = a.fx + a.rx * u + ux * v, dy = a.fy + uy * v, dz = a.fz + a.rz * u + uz * v;
        const double inv = 1.0 / std::sqrt(dx * dx + dy * dy + dz * dz);
        dx *= inv; dy *= inv; dz *= inv;
        Sage2WorldSurfaceSample s{};
        double near = 0.0, far = 0.0;
        for (int i = 0; i < 128 && far < 8000.0; ++i) {
            if (!sampleWorld(eye.x + dx * far, eye.z + dz * far, s)) return {};
            const double clearance = eye.y + dy * far - s.height;
            if (clearance <= 0.0) {
                for (int k = 0; k < 18; ++k) {
                    const double mid = (near + far) * 0.5;
                    if (!sampleWorld(eye.x + dx * mid, eye.z + dz * mid, s)) return {};
                    (eye.y + dy * mid > s.height ? near : far) = mid;
                }
                return Sage2WorldPosition{eye.x + dx * far, s.height, eye.z + dz * far};
            }
            near = far;
            far += std::max(0.5 + far * 0.004, clearance * 0.6);
        }
        return {};
    }

    void applyWorldSettings(const Sage2WorldSettings& s) {
        if (!worldOpen_) return;
        if (session_->world.settings_set(session_->engine, &s) == SAGE2_OK) { worldSettings_ = s; return; }
        console_->append(SAGE2_LOG_WARNING, "World settings rejected by the engine.");
        Sage2WorldSettings current{};
        if (session_->world.settings_get(session_->engine, &current) == SAGE2_OK) worldPanel_->setSettings(current);
    }

    void syncFoci() {
        if (session_->world.set_foci(session_->engine, foci_.data(), static_cast<std::uint32_t>(foci_.size())) != SAGE2_OK)
            console_->append(SAGE2_LOG_WARNING, "The engine rejected the streaming foci.");
        worldStream_->map()->setFoci(foci_);
    }

    // ---- override layer
    void armWorldBrush(bool on) {
        brushArmed_ = on && worldOpen_;
        worldPanel_->setArmed(brushArmed_);
        const auto click = brushArmed_ ? WorldMap::Click::Brush : WorldMap::Click::Teleport;
        if (brushArmed_ || worldMapClick_ == WorldMap::Click::Brush) worldStream_->setClick(worldMapClick_ = click);
    }

    void applyWorldBrush(const Sage2WorldPosition& at) {
        if (!worldOpen_) return;
        auto brush = worldPanel_->brush();
        brush.desc.center = at;
        if (brush.groundHeight) brush.desc.strength = static_cast<float>(at.y);
        undo_.push(new WorldOverrideCommand(*this, worldFile_, worldLayers_[worldFile_].size(), {nextOverrideKey_++, brush.desc}, true));
        status_->setText(QString("%1 at %2, %3").arg(worldOverrideTitle(brush.desc), grouped(at.x), grouped(at.z)));
    }

    void removeWorldOverride(quint64 key) {
        const auto& layer = worldLayers_[worldFile_];
        const auto it = std::find_if(layer.begin(), layer.end(), [key](const LiveOverride& o) { return o.view.key == key; });
        if (it != layer.end()) undo_.push(new WorldOverrideCommand(*this, worldFile_, static_cast<std::size_t>(it - layer.begin()), it->view, false));
    }

    void clearWorldOverrides() {
        const auto layer = worldLayers_[worldFile_];
        if (layer.empty()) return;
        auto all = new QUndoCommand(QString("Remove %1 overrides").arg(layer.size()));
        for (std::size_t i = layer.size(); i-- > 0;) new WorldOverrideCommand(*this, worldFile_, i, layer[i].view, false, all);
        undo_.push(all);
    }

    // The engine applies overrides in the order it received them, and a flatten
    // after a raise is not a raise after a flatten: everything behind an insertion
    // is therefore handed over again.
    void editWorldLayer(const QString& file, std::size_t index, const WorldOverrideView& item, bool add) {
        auto& layer = worldLayers_[file];
        const bool live = worldOpen_ && file == worldFile_;
        auto lift = [&](LiveOverride& o) { if (live && o.engineId) (void)session_->world.override_remove(session_->engine, std::exchange(o.engineId, 0)); };
        if (add) {
            index = std::min(index, layer.size());
            for (std::size_t i = index; i < layer.size(); ++i) lift(layer[i]);
            layer.insert(layer.begin() + static_cast<std::ptrdiff_t>(index), {item, 0});
            if (live)
                for (std::size_t i = index; i < layer.size(); ++i)
                    if (session_->world.override_add(session_->engine, &layer[i].view.desc, &layer[i].engineId) != SAGE2_OK)
                        console_->append(SAGE2_LOG_WARNING, QString("The engine rejected an override: %1").arg(worldOverrideTitle(layer[i].view.desc)));
        } else if (index < layer.size() && layer[index].view.key == item.key) {
            lift(layer[index]);
            layer.erase(layer.begin() + static_cast<std::ptrdiff_t>(index));
        }
        saveWorldLayer(file);
        if (file == worldFile_) syncWorldOverrides();
    }

    // The layer lives beside the cooked file: <world>.overrides.json. Cooking never touches it.
    static QString worldLayerPath(const QString& file) { return file + ".overrides.json"; }

    void saveWorldLayer(const QString& file) {
        QJsonArray items;
        for (const auto& o : worldLayers_[file]) {
            const auto& d = o.view.desc;
            items.append(QJsonObject{{"kind", static_cast<int>(d.kind)}, {"x", d.center.x}, {"y", d.center.y}, {"z", d.center.z},
                                     {"radius_m", static_cast<double>(d.radius_m)}, {"strength", static_cast<double>(d.strength)}, {"biome", static_cast<int>(d.biome)}});
        }
        const auto path = worldLayerPath(file);
        if (items.isEmpty()) { QFile::remove(path); return; }
        QSaveFile out(path);
        const auto text = QJsonDocument(QJsonObject{{"schema", "sage2.world.overrides.v1"}, {"overrides", items}}).toJson();
        if (!out.open(QIODevice::WriteOnly) || out.write(text) != text.size() || !out.commit())
            console_->append(SAGE2_LOG_WARNING, QString("Overrides could not be saved to %1: %2").arg(path, out.errorString()));
    }

    void loadWorldLayer(const QString& file) {
        if (worldLayers_.contains(file)) return; // this session's layer and its undo history are newer
        QFile in(worldLayerPath(file));
        if (!in.exists()) return;
        QJsonParseError error{};
        const auto root = in.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(in.readAll(), &error).object() : QJsonObject{};
        in.close();
        std::vector<LiveOverride> layer;
        bool valid = root["schema"].toString() == "sage2.world.overrides.v1" && root["overrides"].isArray();
        const auto items = root["overrides"].toArray();
        valid = valid && items.size() <= SAGE2_WORLD_MAX_OVERRIDES;
        for (const auto& value : items) {
            if (!valid) break;
            const auto o = value.toObject();
            Sage2WorldOverride d{};
            d.kind = static_cast<std::uint32_t>(o["kind"].toInt(-1));
            d.center = {o["x"].toDouble(NAN), o["y"].toDouble(NAN), o["z"].toDouble(NAN)};
            d.radius_m = static_cast<float>(o["radius_m"].toDouble(NAN));
            d.strength = static_cast<float>(o["strength"].toDouble(NAN));
            d.biome = static_cast<std::uint32_t>(o["biome"].toInt(-1));
            valid = d.kind <= SAGE2_WORLD_OVERRIDE_PAINT_BIOME && d.biome < SAGE2_BIOME_COUNT && std::isfinite(d.center.x) && std::isfinite(d.center.y) &&
                    std::isfinite(d.center.z) && std::isfinite(d.radius_m) && d.radius_m > 0.0f && std::isfinite(d.strength);
            layer.push_back({{nextOverrideKey_++, d}, 0});
        }
        if (valid) { worldLayers_[file] = std::move(layer); return; }
        // Keep the unreadable file: the next edit writes a new one.
        const auto kept = in.fileName() + ".damaged";
        const bool moved = !QFile::exists(kept) && in.rename(kept);
        console_->append(SAGE2_LOG_ERROR, QString("The override layer %1 is damaged and was ignored%2").arg(worldLayerPath(file), moved ? QString("; it was kept as %1").arg(kept) : QString(".")));
    }

    void syncWorldOverrides() {
        std::vector<WorldOverrideView> views;
        for (const auto& o : worldLayers_[worldFile_]) views.push_back(o.view);
        poseDirty_ = true; // the ground under the camera and the target may have moved
        worldPanel_->setOverrides(views);
        worldStream_->map()->setOverrides(std::move(views));
    }

    // ---- throttled refresh: 10 Hz markers, 5 Hz partition, 4 Hz statistics
    void refreshWorldPanels() {
        QElapsedTimer clock;
        clock.start();
        const qint64 now = worldClock_.elapsed();
        auto due = [now](qint64& at, qint64 period) { if (at && now - at < period) return false; at = std::max<qint64>(now, 1); return true; };
        const bool panel = worldPanel_->isVisible(), stream = worldStream_->isVisible();
        auto map = worldStream_->map();
        if ((panel || stream) && due(poseAt_, 100)) {
            Sage2WorldPosition eye{}, origin{}; Sage2Camera lens{}; Sage2WorldSurfaceSample under{};
            const bool moved = worldPose(eye, lens) && (std::memcmp(&eye, &shownEye_, sizeof eye) || lens.yaw_deg != shownLens_.yaw_deg || lens.pitch_deg != shownLens_.pitch_deg);
            // Sampling the generator costs real time, so a resting camera does none.
            if ((moved || poseDirty_) && sampleWorld(eye.x, eye.z, under)) {
                poseDirty_ = false;
                shownEye_ = eye;
                shownLens_ = lens;
                (void)session_->world.camera_get(session_->engine, &eye, &origin);
                const auto target = worldRay(0.5, 0.5, 1.0);
                worldPanel_->setPose(eye, origin, under);
                worldPanel_->setTarget(target, target ? std::hypot(target->x - eye.x, target->y - eye.y, target->z - eye.z) : 0.0);
                map->setCamera(eye, lens.yaw_deg, lens.fov_y_deg);
                map->setBrush(target, static_cast<double>(worldPanel_->brush().desc.radius_m));
            }
        } else if (due(statsAt_, 250)) {
            if (session_->world.stats_get(session_->engine, &worldStats_) == SAGE2_OK && stream) worldStream_->setStats(worldStats_);
        } else if (stream && due(nodesAt_, 200)) {
            auto count = static_cast<std::uint32_t>(worldNodes_.size());
            if (session_->world.nodes_snapshot(session_->engine, worldNodes_.data(), count, &count) == SAGE2_OK) map->setNodes(worldNodes_);
        } else if (stream) {
            map->refineBackdrop(2.0);
        }
        worldUiMs_ = static_cast<double>(clock.nsecsElapsed()) * 1e-6;
        worldUiMaxMs_ = std::max(worldUiMaxMs_, worldUiMs_);
        worldUiSumMs_ += worldUiMs_;
        ++worldUiFrames_;
    }

    void updateWorldCrumb() {
        crumb_->setText(QString("<span style='color:#d9dbe1; font-weight:600'>%1</span>"
                                "<span style='color:#7c818c'>&nbsp;&nbsp;/&nbsp;&nbsp;%2 nodes drawn · %3 trees · %4</span>")
                            .arg(QFileInfo(worldFile_).completeBaseName().toHtmlEscaped()).arg(grouped(worldStats_.drawn_nodes))
                            .arg(grouped(worldStats_.foliage_meshes_drawn + worldStats_.impostors_drawn))
                            .arg(worldStats_.inflight_nodes ? QString("streaming %1").arg(worldStats_.inflight_nodes) : QString("settled")));
    }

    // --------------------------------------------------------- M2 Asset DB & Scene Save/Load
    void initAssetDatabase() {
        const std::filesystem::path dbPath = (m2Test_ || QCoreApplication::arguments().contains("--import-report"))
            ? (captures_ / "sage2_assets.db")
            : projectTest_ ? (captures_ / "showcase_assets.db")
            : (std::filesystem::path{SAGE2_SOURCE_DIR} / "build/sagelab_assets.db");
        std::string err;
        if (!assetDb_.open(dbPath, &err)) {
            console_->append(SAGE2_LOG_WARNING, QString("SQLite AssetDB open failed: %1").arg(QString::fromStdString(err)));
            return;
        }
        const std::filesystem::path srcRoot{SAGE2_SOURCE_DIR};
        const std::array<std::tuple<const char*, std::filesystem::path, Sage2AssetType>, 3> seeds{{
            {"meshes/stanford_bunny_pbr.glb", srcRoot / "reference/Laura/SampleModels/stanford_bunny_pbr.glb", SAGE2_ASSET_MESH},
            {"meshes/dragon_80k.obj", srcRoot / "reference/Ray-Tracing/Assets/Graphics/Dragon_80K.obj", SAGE2_ASSET_MESH},
            {"skyboxes/kloofendal_4k.hdr", srcRoot / "reference/Laura/SampleModels/kloofendal_48d_partly_cloudy_puresky_4k.hdr", SAGE2_ASSET_TEXTURE},
        }};
        for (const auto& [logical, full, ty] : seeds) {
            if (std::filesystem::exists(full)) {
                (void)assetDb_.import_asset(logical, full, ty);
            }
        }
        refreshAssetDbSummary();
    }

    void refreshAssetDbSummary() {
        if (!assetDb_.is_open()) return;
        const auto rows = assetDb_.search();
        std::size_t dirty = 0;
        for (const auto& r : rows) if (r.dirty) ++dirty;
        gameplayPanel_->setAssetDbSummary(QString("SQLite · %1 assets (%2 dirty)").arg(rows.size()).arg(dirty));
    }

    void reimportAssetDb() {
        if (!assetDb_.is_open()) return;
        sage2::assetdb::ReimportReport rep{};
        std::string err;
        if (assetDb_.reimport_all(&rep, &err)) {
            refreshAssetDbSummary();
            console_->append(SAGE2_LOG_INFO, QString("SQLite reimport: scanned=%1 changed=%2 invalidated_deps=%3")
                .arg(rep.scanned).arg(rep.changed).arg(rep.invalidated_dependents));
        }
    }

    bool cookManifestTo(const std::filesystem::path& outPath) {
        if (!assetDb_.is_open()) return false;
        sage2::assetdb::CookReport rep{};
        std::string err;
        if (!assetDb_.cook_manifest(outPath, &rep, &err)) {
            console_->append(SAGE2_LOG_ERROR, QString("Cook failed: %1").arg(QString::fromStdString(err)));
            return false;
        }
        refreshAssetDbSummary();
        console_->append(SAGE2_LOG_INFO, QString("Cooked flat binary manifest %1 (%2 entries, %3 bytes, checksum=0x%4)")
            .arg(QString::fromStdString(outPath.string())).arg(rep.entry_count).arg(rep.manifest_bytes)
            .arg(static_cast<qulonglong>(rep.content_checksum), 16, 16, QChar('0')));
        return true;
    }

    void cookManifestDialog() {
        const QString out = QFileDialog::getSaveFileName(this, "Cook Binary Manifest", "scene.sage2manifest", "SAGE2 Manifest (*.sage2manifest)");
        if (!out.isEmpty()) (void)cookManifestTo(std::filesystem::path{out.toStdString()});
    }

    bool saveSceneTo(const std::filesystem::path& path) {
        if (!attached_) return false;
        if (project_.isOpen()) return saveFullScene(path);
        std::filesystem::create_directories(path.parent_path());
        std::ostringstream out;
        if (!out) return false;
        out.precision(17); // 64-bit positions survive a save
        out << "SAGE2SCENE " << (imports_.isEmpty() ? 1 : 2) << "\n";
        QSet<Sage2Entity> importedEntities;
        for (auto it=imports_.cbegin();it!=imports_.cend();++it) {
            const auto state=captureBundleState(session_->core,session_->scene,session_->lookdev,
                session_->engine,it.key(),it.value(),names_);
            if (state.isEmpty()) {
                console_->append(SAGE2_LOG_ERROR,"Cannot save an imported bundle with foreign asset bindings"); return false;
            }
            const auto bytes=QJsonDocument(state).toJson(QJsonDocument::Compact).toBase64();
            out << "BUNDLE " << bytes.constData() << "\n";
            std::uint32_t count{};
            (void)session_->scene.nodes(session_->engine,it.key(),nullptr,0,&count);
            std::vector<Sage2SceneNode> nodes(count);
            (void)session_->scene.nodes(session_->engine,it.key(),nodes.data(),count,&count);
            for (const auto& node : nodes) importedEntities.insert(node.entity);
        }
        for (const auto& e : entities_) {
            if (importedEntities.contains(e.id)) continue;
            const auto& t = e.transform;
            out << "ENTITY " << e.id << " "
                << t.position.x << " " << t.position.y << " " << t.position.z << " "
                << t.rotation.x << " " << t.rotation.y << " " << t.rotation.z << " " << t.rotation.w << " "
                << t.scale.x << " " << t.scale.y << " " << t.scale.z << "\n";
            if (e.hasRenderable) {
                Sage2MaterialParams m{};
                if (session_->lookdev.material_get(session_->engine, e.renderable.material, &m) == SAGE2_OK) {
                    out << "MATERIAL " << e.id << " "
                        << m.base_color[0] << " " << m.base_color[1] << " " << m.base_color[2] << " "
                        << m.absorption[0] << " " << m.absorption[1] << " " << m.absorption[2] << " " << m.absorption[3] << " "
                        << m.metallic << " " << m.roughness << " " << m.ior << " " << m.flags << "\n";
                }
            }
        }
        std::uint32_t stCount = 0;
        if (session_->gameplay.script_type_count(session_->engine, &stCount) == SAGE2_OK) {
            for (std::uint32_t i = 0; i < stCount; ++i) {
                Sage2ScriptTypeDesc td{};
                if (session_->gameplay.script_get_type(session_->engine, i, &td) != SAGE2_OK) continue;
                for (std::uint32_t p = 0; p < td.property_count; ++p) {
                    float v = 0.0f;
                    if (session_->gameplay.script_property_get_f32(session_->engine, td.type_id, p, &v) == SAGE2_OK) {
                        out << "SCRIPT_PROP " << td.type_id << " " << p << " " << v << "\n";
                    }
                }
            }
        }
        const auto text=out.str();
        QSaveFile file(QString::fromStdString(path.string()));
        if (!file.open(QIODevice::WriteOnly) || file.write(text.data(),static_cast<qint64>(text.size()))!=static_cast<qint64>(text.size())) return false;
        return file.commit();
    }

    bool openSceneFrom(const std::filesystem::path& path) {
        if (!attached_) return false;
        std::ifstream in{path};
        if (!in) return false;
        std::string magic;
        int ver = 0;
        if (!(in >> magic >> ver) || magic != "SAGE2SCENE") return false;
        if (ver == 3) return openFullScene(path);
        if (ver != 1 && ver != 2) return false;
        const auto precedingImports=imports_;
        std::vector<Sage2Entity> newImports;
        auto rollbackImports=[&] {
            for (auto root : newImports) { (void)session_->scene.unload(session_->engine,root); imports_.remove(root); }
            return false;
        };
        std::string tag;
        while (in >> tag) {
            if (tag == "BUNDLE") {
                std::string encoded;
                if (!(in>>encoded) || encoded.size()>64*1024*1024) return rollbackImports();
                QJsonParseError parse{};
                const auto state=QJsonDocument::fromJson(QByteArray::fromBase64(QByteArray::fromStdString(encoded)),&parse).object();
                ImportedBundle bundle; QString error;
                if (parse.error!=QJsonParseError::NoError ||
                    !restoreBundleState(session_->core,session_->scene,session_->lookdev,session_->engine,state,bundle,error)) {
                    console_->append(SAGE2_LOG_ERROR,error); return rollbackImports();
                }
                newImports.push_back(bundle.root); imports_.insert(bundle.root,bundle.directory);
                for (auto it=bundle.names.cbegin();it!=bundle.names.cend();++it) names_[it.key()]=it.value();
            } else if (tag == "ENTITY") {
                Sage2Entity id{};
                Pose t{};
                if (in >> id >> t.position.x >> t.position.y >> t.position.z
                       >> t.rotation.x >> t.rotation.y >> t.rotation.z >> t.rotation.w
                       >> t.scale.x >> t.scale.y >> t.scale.z) {
                    (void)session_->world.entity_transform_set(session_->engine, id, &t);
                }
            } else if (tag == "MATERIAL") {
                Sage2Entity id{};
                Sage2MaterialParams m{};
                m.base_color[3] = 1.0f;
                if (in >> id >> m.base_color[0] >> m.base_color[1] >> m.base_color[2]
                       >> m.absorption[0] >> m.absorption[1] >> m.absorption[2] >> m.absorption[3]
                       >> m.metallic >> m.roughness >> m.ior >> m.flags) {
                    Sage2Renderable r{};
                    if (session_->core.renderable_get(session_->engine, id, &r) == SAGE2_OK) {
                        (void)session_->lookdev.material_set(session_->engine, r.material, &m);
                    }
                }
            } else if (tag == "SCRIPT_PROP") {
                std::uint32_t tid{}, pidx{};
                float v{};
                if (in >> tid >> pidx >> v) {
                    (void)session_->gameplay.script_property_set_f32(session_->engine, tid, pidx, v);
                }
            }
        }
        for (auto it=precedingImports.cbegin();it!=precedingImports.cend();++it) {
            (void)session_->scene.unload(session_->engine,it.key()); imports_.remove(it.key());
            lostBundles_.clear();
        }
        snapshots();
        refreshScriptInspector();
        return true;
    }

    void saveSceneDialog() {
        if (project_.isOpen()) {
            const auto file = QString::fromStdString(projectScene_.string());
            if (saveSceneTo(projectScene_)) console_->append(SAGE2_LOG_INFO, QString("Saved %1").arg(file));
            else console_->append(SAGE2_LOG_ERROR, QString("Cannot save %1").arg(file));
            return;
        }
        const QString out = QFileDialog::getSaveFileName(this, "Save SAGE2 Scene", "showcase.sage2scene", "SAGE2 Scene (*.sage2scene)");
        if (!out.isEmpty() && saveSceneTo(std::filesystem::path{out.toStdString()}))
            console_->append(SAGE2_LOG_INFO, QString("Saved scene to %1").arg(out));
    }

    void openSceneDialog() {
        const QString start = project_.isOpen() ? QFileInfo(QString::fromStdString(projectScene_.string())).absolutePath() : QString{};
        const QString in = QFileDialog::getOpenFileName(this, "Open SAGE2 Scene", start, "SAGE2 Scene (*.sage2scene)");
        if (in.isEmpty()) return;
        const std::filesystem::path path{in.toStdString()};
        if (!openSceneFrom(path)) { console_->append(SAGE2_LOG_ERROR, QString("Cannot open the scene %1").arg(in)); return; }
        if (project_.isOpen()) { projectScene_ = path; showProjectName(); }
        console_->append(SAGE2_LOG_INFO, QString("Loaded scene from %1").arg(in));
    }

    // ------------------------------------------------------------------ standalone projects (LAB.1)
    QString sceneTitle() const {
        return project_.isOpen() ? QString::fromStdString(projectScene_.stem().string()) : QStringLiteral("Showcase Scene");
    }

    // Version 3 scenes describe the whole scene, so they open in a fresh engine.
    bool saveFullScene(const std::filesystem::path& path) {
        if (playing_) { console_->append(SAGE2_LOG_ERROR, "Stop Play mode before saving the scene."); return false; }
        commitEdit();
        snapshots();
        sage2::project::SceneFile scene;
        Sage2Camera camera{};
        if (session_->lookdev.camera_get(session_->engine, &camera) == SAGE2_OK) scene.camera = worldOpen_ ? sceneCamera_ : camera;
        QSet<Sage2Entity> imported;
        for (auto it = imports_.cbegin(); it != imports_.cend(); ++it) {
            // Inside the project the path is relative, so the project can move.
            const auto folder = bundleFolder(it.value());
            const auto state = captureBundleState(session_->core, session_->scene, session_->lookdev, session_->engine, it.key(),
                                                  folder.isEmpty() ? it.value() : folder, names_);
            if (state.isEmpty()) { console_->append(SAGE2_LOG_ERROR, "Cannot save an imported bundle with foreign asset bindings"); return false; }
            scene.bundles.push_back(QJsonDocument(state).toJson(QJsonDocument::Compact).toBase64().toStdString());
            std::uint32_t count{};
            (void)session_->scene.nodes(session_->engine, it.key(), nullptr, 0, &count);
            std::vector<Sage2SceneNode> nodes(count);
            (void)session_->scene.nodes(session_->engine, it.key(), nodes.data(), count, &count);
            for (const auto& node : nodes) imported.insert(node.entity);
        }
        scene.bundles.insert(scene.bundles.end(), lostBundles_.begin(), lostBundles_.end());
        const auto guid = [this](Sage2AssetHandle handle) {
            Sage2AssetInfo info{};
            return handle && session_->core.asset_get_info(session_->engine, handle, &info) == SAGE2_OK ? info.guid : Sage2AssetGuid{};
        };
        QSet<Sage2AssetHandle> materials;
        for (const auto& e : entities_) {
            if (imported.contains(e.id)) continue;
            auto& out = scene.entities.emplace_back();
            out.name = e.name.toStdString();
            out.transform = e.transform;
            if (!e.hasRenderable) continue;
            out.mesh = guid(e.renderable.mesh);
            out.material = guid(e.renderable.material);
            Sage2MaterialParams params{};
            if (!materials.contains(e.renderable.material) &&
                session_->lookdev.material_get(session_->engine, e.renderable.material, &params) == SAGE2_OK) {
                materials.insert(e.renderable.material);
                scene.materials.emplace_back(out.material, params);
            }
        }
        // Values of scripts that are not loaded right now are kept, not lost.
        auto properties = sceneProperties_;
        forEachScriptProperty([&](const Sage2ScriptTypeDesc& type, const Sage2PropertyDesc& property) {
            float value{};
            if (session_->gameplay.script_property_get_f32(session_->engine, type.type_id, property.property_index, &value) == SAGE2_OK)
                properties[{type.name, property.name}] = value;
        });
        for (const auto& [name, value] : properties) scene.properties.push_back({name.first, name.second, value});
        const auto text = sage2::project::write_scene(scene);
        QSaveFile file(QString::fromStdString(path.string()));
        if (!file.open(QIODevice::WriteOnly) || file.write(text.data(), static_cast<qint64>(text.size())) != static_cast<qint64>(text.size()) || !file.commit())
            return false;
        sceneProperties_ = std::move(properties);
        project_.refreshMetadata();
        return true;
    }
    // Folder of an import relative to the open project; empty if it lies elsewhere.
    QString bundleFolder(const QString& directory) const {
        return project_.isOpen() ? QString::fromStdString(sage2::project::path_in_project(project_.project(), directory.toStdString())) : QString{};
    }
    // Zero, which means any, for imports outside the project: scripts cannot name those.
    Sage2AssetGuid bundleNamespace(const QString& directory) const {
        const auto folder = bundleFolder(directory).toStdString();
        return folder.empty() ? 0 : sage2::project::bundle_namespace(folder);
    }

    // Everything is read and checked first; only then is the present scene replaced.
    bool openFullScene(const std::filesystem::path& path) {
        if (playing_) { console_->append(SAGE2_LOG_ERROR, "Stop Play mode before opening a scene."); return false; }
        QFile file(QString::fromStdString(path.string()));
        if (!file.open(QIODevice::ReadOnly) || file.size() > static_cast<qint64>(sage2::project::kMaxSceneBytes)) return false;
        const auto bytes = file.readAll();
        const auto scene = sage2::project::read_scene({bytes.constData(), static_cast<std::size_t>(bytes.size())});
        if (!scene) { console_->append(SAGE2_LOG_ERROR, QString("%1: %2").arg(file.fileName(), QString::fromStdString(scene.error()))); return false; }

        closeWorld();
        edit_.active = false;
        undo_.clear(); // its commands name entities that are about to go
        for (auto it = imports_.cbegin(); it != imports_.cend(); ++it) (void)session_->scene.unload(session_->engine, it.key());
        imports_.clear();
        lostBundles_.clear();
        // The look-dev scene brings the built-in shapes and materials; its entities are not wanted.
        if (session_->lookdev.load_showcase(session_->engine, {}, {}) != SAGE2_OK) return false;
        std::uint32_t count{};
        session_->check(session_->graphics.scene_items(session_->engine, nullptr, 0, &count), "scene count");
        std::vector<Sage2SceneItem> items(count);
        session_->check(session_->graphics.scene_items(session_->engine, items.data(), count, &count), "scene items");
        for (const auto& item : items) (void)session_->core.entity_destroy(session_->engine, item.entity);
        names_.clear();
        selected_ = 0;
        selectedAsset_ = 0;

        for (const auto& encoded : scene->bundles) {
            auto state = QJsonDocument::fromJson(QByteArray::fromBase64(QByteArray::fromStdString(encoded))).object();
            const auto folder = state["bundle"].toString();
            if (project_.isOpen() && QDir::isRelativePath(folder)) state["bundle"] = QString::fromStdString((project_.project().root / folder.toStdString()).string());
            ImportedBundle bundle; QString error;
            if (!restoreBundleState(session_->core, session_->scene, session_->lookdev, session_->engine, state, bundle, error,
                                    bundleNamespace(state["bundle"].toString()))) {
                lostBundles_.push_back(encoded);
                console_->append(SAGE2_LOG_ERROR, QString("The imported scene %1 cannot be restored: %2. It stays in the scene file and returns once its folder is back.").arg(folder, error));
                continue;
            }
            imports_.insert(bundle.root, bundle.directory);
            for (auto it = bundle.names.cbegin(); it != bundle.names.cend(); ++it) names_[it.key()] = it.value();
        }
        const auto find = [this](Sage2AssetGuid guid, Sage2AssetType type) {
            Sage2AssetHandle handle{};
            return session_->core.asset_find(session_->engine, guid, type, &handle) == SAGE2_OK ? handle : Sage2AssetHandle{};
        };
        for (const auto& [guid, params] : scene->materials)
            if (const auto handle = find(guid, SAGE2_ASSET_MATERIAL)) (void)session_->lookdev.material_set(session_->engine, handle, &params);
        for (const auto& e : scene->entities) {
            Sage2Entity entity{};
            if (session_->core.entity_create(session_->engine, &entity) != SAGE2_OK) { console_->append(SAGE2_LOG_ERROR, "Entity capacity reached; the scene is incomplete."); break; }
            const auto name = QString::fromStdString(e.name);
            names_[entity] = name;
            if (session_->world.entity_transform_set(session_->engine, entity, &e.transform) != SAGE2_OK)
                console_->append(SAGE2_LOG_WARNING, QString("“%1” has a position or scale that the engine refused.").arg(name));
            if (!e.mesh && !e.material) continue;
            const Sage2Renderable look{find(e.mesh, SAGE2_ASSET_MESH), find(e.material, SAGE2_ASSET_MATERIAL)};
            if (!look.mesh || !look.material || session_->core.renderable_set(session_->engine, entity, &look) != SAGE2_OK)
                console_->append(SAGE2_LOG_WARNING, QString("“%1” uses a mesh or material that is not available, so it is not drawn.").arg(name));
        }
        if (scene->camera) (void)session_->lookdev.camera_set(session_->engine, &*scene->camera);
        sceneProperties_.clear();
        for (const auto& p : scene->properties) sceneProperties_[{p.type, p.property}] = p.value;
        applySceneProperties();
        snapshots();
        refreshScriptInspector();
        syncViewportOverlay();
        return true;
    }

    template <typename F> void forEachScriptProperty(F&& visit) {
        std::uint32_t types{};
        if (session_->gameplay.script_type_count(session_->engine, &types) != SAGE2_OK) return;
        for (std::uint32_t i = 0; i < types; ++i) {
            Sage2ScriptTypeDesc type{};
            if (session_->gameplay.script_get_type(session_->engine, i, &type) != SAGE2_OK) continue;
            for (std::uint32_t p = 0; p < type.property_count; ++p) {
                Sage2PropertyDesc property{};
                if (session_->gameplay.script_get_property(session_->engine, type.type_id, p, &property) == SAGE2_OK) visit(type, property);
            }
        }
    }
    // The engine remembers script values by name, also from another project. Start from the defaults.
    void applySceneProperties() {
        forEachScriptProperty([&](const Sage2ScriptTypeDesc& type, const Sage2PropertyDesc& property) {
            const auto it = sceneProperties_.find({type.name, property.name});
            (void)session_->gameplay.script_property_set_f32(session_->engine, type.type_id, property.property_index,
                                                             it == sceneProperties_.end() ? property.default_value : it->second);
        });
    }

    void connectProject() {
        project_.message = [this](bool error, const QString& text) { console_->append(error ? SAGE2_LOG_ERROR : SAGE2_LOG_WARNING, text); };
        project_.buildFinished = [this](bool good) { projectBuilt(good); };
        codePanel_->log = [this](const QString& text) { console_->append(SAGE2_LOG_INFO, text); };
        codePanel_->scriptSaved = [this] {
            if (!project_.trusted()) return;
            if (project_.building()) scriptBuildQueued_ = true;
            else buildProjectScripts();
        };
    }

    void showCode() {
        if (dockWidgetArea(codeDock_) == Qt::NoDockWidgetArea) addDockWidget(Qt::BottomDockWidgetArea, codeDock_);
        codeDock_->show();
        codeDock_->raise();
        resizeDocks({codeDock_}, {std::min(400, height() / 2)}, Qt::Vertical);
    }

    void openProjectDialog() {
        const auto file = QFileDialog::getOpenFileName(this, "Open Project", {}, "SAGE2 Project (sage2.project.json)");
        if (!file.isEmpty()) openProject(file);
    }
    void fillRecentMenu() {
        recentMenu_->clear();
        const auto recent = ProjectSession::recent();
        for (const auto& path : recent)
            recentMenu_->addAction(QDir::toNativeSeparators(path), this, [this, path] { openProject(path); });
        if (recent.isEmpty()) { recentMenu_->addAction("No recent projects")->setEnabled(false); return; }
        recentMenu_->addSeparator();
        recentMenu_->addAction("Clear List", this, [] { ProjectSession::clearRecent(); });
    }

    bool openProject(const QString& path) {
        if (!attached_) return false;
        if (importer_.running()) { console_->append(SAGE2_LOG_WARNING, "Wait for the Blender import to finish before opening a project."); return false; }
        if (!codePanel_->confirmClose()) return false;
        if (playing_) stopPlayMode();
        if (!project_.open(path)) {
            browserDock_->setCurrent(1);
            if (!automated()) QMessageBox::warning(this, "Open Project", "This project cannot be opened. The Console lists what is wrong.");
            return false;
        }
        scriptBuildQueued_ = false;
        codePanel_->setProject(QFileInfo(QString::fromStdString(project_.project().root.string())).canonicalFilePath());
        // Scripts of the sample game or the previous project are not part of this one.
        (void)session_->gameplay.script_clear_registry(session_->engine);
        sceneProperties_.clear();
        scriptsReady_ = false;
        const auto& manifest = project_.project().manifest;
        projectScene_ = project_.entryScene();
        if (!openSceneFrom(projectScene_)) {
            // Staying open would let Save write the scene on screen over the file that could not be read.
            console_->append(SAGE2_LOG_ERROR, QString("The start scene cannot be opened: %1").arg(QString::fromStdString(projectScene_.string())));
            closeProject();
            browserDock_->setCurrent(1);
            if (!automated()) QMessageBox::warning(this, "Open Project", "The project's start scene cannot be read. The Console lists what is wrong.");
            return false;
        }
        Sage2RenderSettings settings{};
        if (session_->lookdev.settings_get(session_->engine, &settings) == SAGE2_OK) {
            settings.render_mode = manifest.render_mode == "RASTER_PREVIEW" ? SAGE2_RENDER_MODE_RASTER_PREVIEW
                                 : manifest.render_mode == "HYBRID_RT_OFF" ? SAGE2_RENDER_MODE_HYBRID_RT_OFF
                                 : manifest.render_mode == "HYBRID_RT_ON" ? SAGE2_RENDER_MODE_HYBRID_RT_ON : SAGE2_RENDER_MODE_REFERENCE_PT;
            if (session_->lookdev.settings_set(session_->engine, &settings) == SAGE2_OK) renderSettings_->setSettings(settings);
        }
        std::string error;
        if (!assetDb_.open(project_.project().root / ".sage2" / "assetdb.sqlite", &error))
            console_->append(SAGE2_LOG_WARNING, QString("SQLite AssetDB open failed: %1").arg(QString::fromStdString(error)));
        refreshAssetDbSummary();
        refreshScriptInspector();
        showProjectName();
        console_->append(SAGE2_LOG_INFO, QString("Opened project %1").arg(project_.name()));

        if (!project_.trusted() && !automated()) {
            QMessageBox question(QMessageBox::Question, "Open Project", QString("Do you trust the scripts of “%1”?").arg(project_.name()), QMessageBox::NoButton, this);
            question.setInformativeText("The build, language server and Play can run project code on this computer. Trust only projects whose author you know. "
                                        "Without scripts you can still look at the scene and edit it.");
            auto yes = question.addButton("Trust and Build", QMessageBox::AcceptRole);
            question.setDefaultButton(question.addButton("Open Without Scripts", QMessageBox::RejectRole));
            question.exec();
            if (question.clickedButton() == yes) project_.trust();
        }
        if (project_.trusted()) buildProjectScripts();
        return true;
    }

    void closeProject() {
        if (!project_.isOpen()) return;
        if (!codePanel_->confirmClose()) return;
        if (playing_) stopPlayMode();
        codePanel_->setProject();
        scriptBuildQueued_ = false;
        assetDb_.close();
        project_.close();
        scriptsReady_ = false;
        projectScene_.clear();
        sceneProperties_.clear();
        (void)session_->gameplay.script_clear_registry(session_->engine);
        undo_.clear();
        for (auto it = imports_.cbegin(); it != imports_.cend(); ++it) (void)session_->scene.unload(session_->engine, it.key());
        imports_.clear();
        lostBundles_.clear();
        for (const auto& e : entities_) (void)session_->core.entity_destroy(session_->engine, e.id);
        loadShowcaseScene();
        initAssetDatabase();
        refreshScriptInspector();
        showProjectName();
        console_->append(SAGE2_LOG_INFO, "Closed the project");
    }

    void showProjectName() {
        const bool open = project_.isOpen();
        setWindowTitle(open ? project_.name() + QStringLiteral(" — SAGE·Lab") : QStringLiteral("SAGE·Lab"));
        projectLabel_->setTextFormat(Qt::PlainText);
        projectLabel_->setText(open ? project_.name() : QStringLiteral("Showcase"));
        outliner_->setTitle(sceneTitle());
        buildScripts_->setEnabled(open);
        openSource_->setEnabled(open);
        closeProject_->setEnabled(open);
    }

    void buildProjectScripts() {
        if (!project_.isOpen() || project_.building()) return;
        if (!project_.trusted()) {
            if (automated() || QMessageBox::question(this, "Build Scripts", QString("Building runs code from “%1” on this computer. Do you trust its author?")
                                   .arg(project_.name())) != QMessageBox::Yes) return;
            project_.trust();
        }
        console_->append(SAGE2_LOG_INFO, "Building the project's scripts...");
        buildScripts_->setEnabled(false);
        project_.build();
    }
    void projectBuilt(bool good) {
        ++projectBuilds_;
        buildScripts_->setEnabled(project_.isOpen());
        codePanel_->setBuildProblems(project_.buildProblems());
        if (std::exchange(scriptBuildQueued_, false)) { buildProjectScripts(); return; }
        if (!good) {
            console_->append(SAGE2_LOG_ERROR, playing_ ? "Script build failed; the last good scripts keep running." : "Script build failed.");
            browserDock_->setCurrent(1);
            return;
        }
        console_->append(SAGE2_LOG_INFO, "Script build finished.");
        if (project_.trusted()) {
            const auto solution = project_.project().path(project_.project().manifest.script_solution);
            codePanel_->startServer(QStringLiteral(SAGELAB_LSP_MANIFEST), QString::fromStdString(projectTools().dotnet.string()),
                                    QString::fromStdString(solution.string()));
        }
        if (playing_) swapProjectScripts();
        else loadProjectScripts();
    }

    bool startScripts(const std::filesystem::path& library) {
#ifdef SAGE2_WITH_SCRIPTING
        if (library.empty()) return false;
        if (!scriptHost_) {
            scriptHost_ = std::make_unique<sage2::player::CoreClrHost>(
                std::filesystem::path{SAGE2_DOTNET_ROOT}, std::filesystem::path{SAGE2_MANAGED_DIR} / "host/Sage2.Host.dll");
        }
        playClock_.restart();
        if (scriptHost_->load(library) == SAGE2_OK &&
            scriptHost_->initialize(session_->core, session_->engine, &session_->gameplay) == SAGE2_OK) return true;
        std::uint32_t cycles{};
        (void)scriptHost_->unload(&cycles);
#else
        (void)library;
#endif
        return false;
    }
    // Starting the scripts once registers their inspector fields and proves that they load.
    void loadProjectScripts() {
#ifdef SAGE2_WITH_SCRIPTING
        (void)session_->gameplay.script_clear_registry(session_->engine);
        if (!startScripts(project_.stage())) { console_->append(SAGE2_LOG_ERROR, "The project's scripts were built but do not start."); return; }
        (void)session_->gameplay.physics_quiesce(session_->engine);
        std::uint32_t cycles{};
        if (scriptHost_->unload(&cycles) != SAGE2_OK) { console_->append(SAGE2_LOG_ERROR, "The project's scripts could not be unloaded. Restart SAGE·Lab before playing."); return; }
        applySceneProperties();
        refreshScriptInspector();
        snapshots();
        scriptsReady_ = true;
        console_->append(SAGE2_LOG_INFO, "The project's scripts are ready to play.");
#endif
    }
    void swapProjectScripts() {
#ifdef SAGE2_WITH_SCRIPTING
        const auto library = project_.stage();
        if (library.empty()) return;
        (void)session_->gameplay.physics_quiesce(session_->engine);
        std::uint32_t cycles{};
        const bool unloaded = scriptHost_->unload(&cycles) == SAGE2_OK;
        if (!unloaded || !startScripts(library)) {
            console_->append(SAGE2_LOG_ERROR, unloaded ? "The new scripts do not start; Play mode ended." : "The old scripts could not be unloaded; Play mode ended.");
            endPlay();
            return;
        }
        ++scriptReloadCount_;
        gameplayPanel_->setPlaying(true, ++playRevision_);
        refreshScriptInspector();
        snapshots();
        console_->append(SAGE2_LOG_INFO, QString("Reloaded the project's scripts (old ones collected in %1 GC cycles).").arg(cycles));
#endif
    }
    void endPlay() {
        playing_ = false;
        for (const auto& [id, pose] : prePlaySnapshot_) (void)session_->world.entity_transform_set(session_->engine, id, &pose);
        prePlaySnapshot_.clear();
        gameplayPanel_->setPlaying(false, playRevision_);
        snapshots();
    }
    // LAB.1 self-test: one step after another, each waiting for what the one before started.
    bool projectTestStep(const Sage2GraphicsFrame& frame) {
        if (QCoreApplication::arguments().contains("--code-self-test")) return codeTestStep();
        const auto need = [](bool good, const char* what) { if (!good) throw std::runtime_error(std::string{"project self-test: "} + what); };
        const auto path = argument("--project-self-test");
        const auto script = QDir(path).filePath("Scripts/GameMode.cs");
        const auto rewriteFile = [&](const QString& name, const QByteArray& from, const QByteArray& to) {
            QFile file(name);
            need(file.open(QIODevice::ReadOnly), "read the file");
            auto text = file.readAll();
            file.close();
            need(text.count(from) == 1, "the text to change");
            need(file.open(QIODevice::WriteOnly) && file.write(text.replace(from, to)) > 0, "write the file");
        };
        const auto rewrite = [&](const QByteArray& from, const QByteArray& to) { rewriteFile(script, from, to); };
        const auto named = [&](const QString& name) -> const EntityView* {
            for (const auto& e : entities_) if (e.name == name) return &e;
            return nullptr;
        };
        const auto ball = [&] { // the only entity that the scripts made
            snapshots();
            need(entities_.size() == 5, "scene entities and one ball");
            return newestPose();
        };
        const auto radius = [&](std::optional<float> set) {
            Sage2ScriptTypeDesc type{};
            std::uint32_t types{};
            session_->check(session_->gameplay.script_type_count(session_->engine, &types), "script types");
            need(types == 1, "exactly the project's script type");
            session_->check(session_->gameplay.script_get_type(session_->engine, 0, &type), "script type");
            need(std::string{type.name} == "GameMode" && type.property_count == 2, "GameMode with two fields");
            if (set) session_->check(session_->gameplay.script_property_set_f32(session_->engine, type.type_id, 0, *set), "set Radius");
            float value{};
            session_->check(session_->gameplay.script_property_get_f32(session_->engine, type.type_id, 0, &value), "get Radius");
            return value;
        };
        const auto metadata = [&] {
            QFile file(QDir(path).filePath(".sage2/project.meta.json"));
            need(file.open(QIODevice::ReadOnly), "the metadata file");
            return QJsonDocument::fromJson(file.readAll()).object();
        };
        const auto listed = [&](const char* list, const QString& id) {
            for (const auto& item : metadata()[list].toArray()) if (item.toObject()["id"] == id) return item.toObject();
            return QJsonObject{};
        };
        // The engine knows the import under the numbers that scripts are compiled with.
        const auto imported = [&] {
            for (const auto& [id, type] : {std::pair{"Tree/Mesh/Crown", SAGE2_ASSET_MESH}, std::pair{"Tree/Material/Leaf", SAGE2_ASSET_MATERIAL}}) {
                const auto guid = listed("assets", id)["guid"].toString().toULongLong(nullptr, 16);
                Sage2AssetHandle handle{};
                if (!guid || session_->core.asset_find(session_->engine, guid, type, &handle) != SAGE2_OK) return false;
            }
            return imports_.size() == 1;
        };
        need(++projectWait_ < 6000, "a step took too long");
        if (projectWait_ < 5) return false;
        switch (projectStep_) {
        case 0: {
            need(!openProject(path + "/nowhere") && !project_.isOpen(), "a missing project must not open");
            need(entities_.size() == 7, "a failed open must leave the scene alone");
            const auto sceneFile = QDir(path).filePath("Scenes/Main.sage2scene");
            rewriteFile(sceneFile, "ENTITY Pillar", "ENTITYPillar");
            need(!openProject(path) && !project_.isOpen() && entities_.size() == 7, "a project with a damaged scene must not open");
            rewriteFile(sceneFile, "ENTITYPillar", "ENTITY Pillar");
            need(openProject(path) && project_.isOpen() && entities_.size() == 4 && named("Pillar"), "the start scene");
            need(windowTitle().startsWith("Orbit") && outliner_->title() == "Main", "the project and scene names");
            std::uint32_t types{};
            session_->check(session_->gameplay.script_type_count(session_->engine, &types), "script types");
            need(!project_.trusted() && !project_.building() && types == 0, "no script may be built or run before the project is trusted");
            project_.trust();
            buildProjectScripts();
            break;
        }
        case 1:
            if (!projectBuilds_) return false;
            need(scriptsReady_ && entities_.size() == 4, "the project's scripts load");
            need(radius({}) == 1.5f && radius(1.25f) == 1.25f, "the script's fields");
            togglePlayMode();
            need(playing_, "Play starts the project's scripts");
            break;
        case 2: {
            if (projectWait_ < 40) return false;
            const auto at = ball();
            need(std::abs(std::hypot(at.position.x, at.position.z) - 1.25) < 1e-3 && at.position.y == 0.5 && at.position.z != 0, "the ball moves on the edited radius");
            if (!frame.captured_bytes) { captureRequested_ = true; return false; }
            captureRequested_ = false;
            session_->capture(captures_ / "project_play.ppm", frame);
            rewrite("y = 0.5f", "y = 1.25f");
            hotReloadGameplay();
            break;
        }
        case 3:
            if (projectBuilds_ < 2) return false;
            need(playing_ && playRevision_ == 2 && scriptReloadCount_ == 1 && ball().position.y == 1.25, "the changed script runs");
            rewrite("y = 1.25f", "y = oops");
            hotReloadGameplay();
            break;
        case 4: {
            if (projectBuilds_ < 3) return false;
            need(playing_ && playRevision_ == 2 && ball().position.y == 1.25, "a failed build keeps the last good scripts");
            rewrite("y = oops", "y = 0.5f");
            togglePlayMode();
            need(!playing_ && entities_.size() == 4, "Stop removes what the scripts made");
            const auto pillar = named("Pillar")->id;
            Pose pose{};
            session_->check(session_->world.entity_transform_get(session_->engine, pillar, &pose), "Pillar pose");
            pose.position.x = 0.1;
            applyTransform(pillar, pose);
            applyName(pillar, "Café 100%");
            need(listed("scenes", "Main")["path"] == "Scenes/Main.sage2scene" && metadata()["assets"].toArray().isEmpty(), "metadata of a new project");
            completeBundleImport(QDir(path).filePath("../Bundle"));
            need(imported() && bundleFolder(imports_.cbegin().value()) == "Assets/Tree" && entities_.size() == 7, "the import lies in the project under fixed GUIDs");
            need(saveSceneTo(projectScene_), "save the scene");
            closeProject();
            need(!project_.isOpen() && entities_.size() == 7 && windowTitle() == "SAGE·Lab" && outliner_->title() == "Showcase Scene", "Close Project returns to the showcase");
            const auto recent = ProjectSession::recent();
            need(recent.size() == 1, "one recent project");
            scriptsReady_ = false;
            need(openProject(recent.front()) && project_.building(), "a trusted recent project opens and builds");
            need(imported() && entities_.size() == 7, "the import comes back with the same GUIDs");
            // Without its folder an import cannot be shown, but saving must not lose it.
            QDir assets(QDir(path).filePath("Assets"));
            need(assets.rename("Tree", "Moved") && openSceneFrom(projectScene_) && imports_.isEmpty() && entities_.size() == 4, "a missing import");
            need(saveSceneTo(projectScene_) && listed("assets", "Tree/Mesh/Crown").isEmpty() && !listed("assets", "Moved/Mesh/Crown").isEmpty(), "the renamed asset");
            need(assets.rename("Moved", "Tree") && openSceneFrom(projectScene_), "the folder is back");
            project_.refreshMetadata();
            need(imported() && entities_.size() == 7, "the import is back");
            need(QFile::copy(QString::fromStdString(projectScene_.string()), QDir(path).filePath("Scenes/Copy.sage2scene")), "copy a scene");
            need(named("Café 100%") && named("Café 100%")->transform.position.x == 0.1, "the saved scene");
            break;
        }
        case 5: {
            if (projectBuilds_ < 4 || listed("scenes", "Copy").isEmpty()) return false; // noticed without being told
            need(scriptsReady_ && radius({}) == 1.25f, "the saved script value");
            if (projectWait_ < 40) return false;
            if (!frame.captured_bytes) { captureRequested_ = true; return false; }
            session_->capture(captures_ / "project_scene.ppm", frame);
            need(grab().save(QString::fromStdString((captures_ / "project_window.png").string())), "window picture");
            const auto info = session_->info();
            need(!info.validation_errors && !info.validation_warnings, "no Vulkan validation messages");
            std::ofstream{captures_ / "project_result.json"} << "{\"builds\":" << projectBuilds_ << ",\"reloads\":" << scriptReloadCount_
                << ",\"validation_errors\":" << info.validation_errors << ",\"validation_warnings\":" << info.validation_warnings << "}\n";
            std::puts("PASS Qt project: open, trust, build, play, reload, failed build, import, save, close and reopen, metadata");
            timer_.stop();
            close();
            return true;
        }
        }
        ++projectStep_;
        projectWait_ = 0;
        return false;
    }
#include "code/live_test.inl"
    // The entity that was not there before Play.
    Pose newestPose() const {
        for (const auto& e : entities_)
            if (std::none_of(prePlaySnapshot_.begin(), prePlaySnapshot_.end(), [&](const auto& p) { return p.first == e.id; })) return e.transform;
        throw std::runtime_error("project self-test: no script entity");
    }

    void startProjectPlay() {
        if (!project_.built() || project_.building()) {
            console_->append(SAGE2_LOG_WARNING, project_.building() ? "The project's scripts are still building." : "Build the project's scripts before playing.");
            if (!project_.building()) buildProjectScripts();
            return;
        }
        commitEdit();
        prePlaySnapshot_.clear();
        for (const auto& e : entities_) prePlaySnapshot_.emplace_back(e.id, e.transform);
        if (!startScripts(project_.stage())) {
            prePlaySnapshot_.clear();
            console_->append(SAGE2_LOG_ERROR, "The project's scripts do not start.");
            return;
        }
        playing_ = true;
        playRevision_ = 1;
        gameplayPanel_->setPlaying(true, playRevision_);
        refreshScriptInspector();
        snapshots();
        console_->append(SAGE2_LOG_INFO, QString("Playing %1.").arg(project_.name()));
    }

    // --------------------------------------------------------- M2 Play / Reload / Stop (CoreCLR + Jolt)
    void refreshScriptInspector() {
        std::vector<ScriptTypeView> views;
        std::uint32_t count = 0;
        if (session_->gameplay.script_type_count(session_->engine, &count) == SAGE2_OK) {
            for (std::uint32_t i = 0; i < count; ++i) {
                ScriptTypeView sv{};
                if (session_->gameplay.script_get_type(session_->engine, i, &sv.desc) != SAGE2_OK) continue;
                for (std::uint32_t p = 0; p < sv.desc.property_count; ++p) {
                    ScriptPropertyView pv{};
                    if (session_->gameplay.script_get_property(session_->engine, sv.desc.type_id, p, &pv.desc) != SAGE2_OK) continue;
                    (void)session_->gameplay.script_property_get_f32(session_->engine, sv.desc.type_id, p, &pv.value);
                    sv.props.push_back(pv);
                }
                views.push_back(std::move(sv));
            }
        }
        gameplayPanel_->setScripts(views);
    }

    void togglePlayMode() {
        importer_.finished={}; importer_.diagnostic={}; importer_.cancel();
        if (playing_) stopPlayMode();
        else startPlayMode(1);
    }

    void startPlayMode(int revision) {
#ifdef SAGE2_WITH_SCRIPTING
        if (!attached_ || playing_) return;
        if (project_.isOpen()) { startProjectPlay(); return; }
        prePlaySnapshot_.clear();
        for (const auto& e : entities_) prePlaySnapshot_.emplace_back(e.id, e.transform);
        if (!scriptHost_) {
            const std::filesystem::path managed{SAGE2_MANAGED_DIR};
            scriptHost_ = std::make_unique<sage2::player::CoreClrHost>(
                std::filesystem::path{SAGE2_DOTNET_ROOT}, managed / "host/Sage2.Host.dll");
        }
        const std::filesystem::path dll = std::filesystem::path{SAGE2_MANAGED_DIR} /
            (revision == 2 ? "game-v2/Sage2.SampleGame.dll" : "game-v1/Sage2.SampleGame.dll");
        if (scriptHost_->load(dll) != SAGE2_OK) {
            console_->append(SAGE2_LOG_ERROR, "Failed to load C# gameplay assembly into collectible ALC.");
            return;
        }
        if (scriptHost_->initialize(session_->core, session_->engine, &session_->gameplay) != SAGE2_OK) {
            std::uint32_t cyc{};
            (void)scriptHost_->unload(&cyc);
            console_->append(SAGE2_LOG_ERROR, "C# gameplay init failed.");
            return;
        }
        playing_ = true;
        playClock_.restart();
        playRevision_ = revision;
        gameplayPanel_->setPlaying(true, revision);
        refreshScriptInspector();
        snapshots();
        console_->append(SAGE2_LOG_INFO, QString("PIE started (CoreCLR collectible ALC v%1 + Jolt Physics 60Hz).").arg(revision));
#else
        (void)revision;
        console_->append(SAGE2_LOG_WARNING, "Build with SAGE2_BUILD_SCRIPTING=ON to enable C# Play-In-Editor.");
#endif
    }

    void stopPlayMode() {
#ifdef SAGE2_WITH_SCRIPTING
        if (!playing_ || !scriptHost_) return;
        (void)session_->gameplay.physics_quiesce(session_->engine);
        std::uint32_t cycles = 0;
        (void)scriptHost_->unload(&cycles);
        playing_ = false;
        // Restore authored pre-Play transforms cleanly.
        for (const auto& [id, xf] : prePlaySnapshot_) {
            (void)session_->world.entity_transform_set(session_->engine, id, &xf);
        }
        prePlaySnapshot_.clear();
        gameplayPanel_->setPlaying(false, playRevision_);
        snapshots();
        console_->append(SAGE2_LOG_INFO, QString("PIE stopped cleanly · collectible ALC unloaded in %1 GC cycles · scene restored.").arg(cycles));
#endif
    }

    void hotReloadGameplay() {
#ifdef SAGE2_WITH_SCRIPTING
        if (!playing_ || !scriptHost_) return;
        if (project_.isOpen()) { buildProjectScripts(); return; } // projectBuilt swaps them in
        const int nextRev = (playRevision_ == 1) ? 2 : 1;
        (void)session_->gameplay.physics_quiesce(session_->engine);
        std::uint32_t cycles = 0;
        if (scriptHost_->unload(&cycles) != SAGE2_OK) {
            console_->append(SAGE2_LOG_ERROR, "Hot-reload ALC unload failed.");
            playing_ = false;
            gameplayPanel_->setPlaying(false, playRevision_);
            return;
        }
        const std::filesystem::path dll = std::filesystem::path{SAGE2_MANAGED_DIR} /
            (nextRev == 2 ? "game-v2/Sage2.SampleGame.dll" : "game-v1/Sage2.SampleGame.dll");
        if (scriptHost_->load(dll) != SAGE2_OK ||
            scriptHost_->initialize(session_->core, session_->engine, &session_->gameplay) != SAGE2_OK) {
            console_->append(SAGE2_LOG_ERROR, "Hot-reload failed to load/init new C# revision.");
            playing_ = false;
            gameplayPanel_->setPlaying(false, playRevision_);
            return;
        }
        playRevision_ = nextRev;
        playClock_.restart();
        ++scriptReloadCount_;
        gameplayPanel_->setPlaying(true, nextRev);
        refreshScriptInspector();
        snapshots();
        console_->append(SAGE2_LOG_INFO, QString("Hot-reloaded C# gameplay -> v%1 (ALC collected in %2 GC cycles).").arg(nextRev).arg(cycles));
#endif
    }

    void configureBlenderImport() {
        QSettings settings;
        QDialog dialog(this); dialog.setWindowTitle("Blender Import");
        auto form=new QFormLayout(&dialog);
        auto manifest=new QLineEdit(settings.value("import/saltimboccaManifest",QStringLiteral(SAGE2_SALTIMBOCCA_MANIFEST)).toString());
        auto blender=new QLineEdit(settings.value("import/blender").toString());
        blender->setPlaceholderText("Automatic: PATH and standard Blender installations");
        auto addPath=[&](QString title,QLineEdit* edit,QString filter) {
            auto row=new QWidget; auto layout=new QHBoxLayout(row); layout->setContentsMargins(0,0,0,0);
            auto browse=new QPushButton("Browse..."); layout->addWidget(edit); layout->addWidget(browse);
            connect(browse,&QPushButton::clicked,&dialog,[&,edit,filter] {
                const auto file=QFileDialog::getOpenFileName(&dialog,"Choose local file",edit->text(),filter);
                if (!file.isEmpty()) edit->setText(file);
            });
            form->addRow(title,row);
        };
        addPath("Saltimbocca plugin",manifest,"Process manifest (plugin.json)");
        addPath("Blender executable",blender,{});
        auto plugins=new QCheckBox("Run project-local Saltimbocca Python scripts");
        plugins->setChecked(settings.value("import/projectPlugins",false).toBool());
        form->addRow(plugins);
        auto information=new QLabel("Imports current-frame static models and PBR textures. Blender runs separately; simulation caches are excluded.");
        information->setWordWrap(true); form->addRow(information);
        auto detect=new QPushButton("Detect / Check Blender"); form->addRow(detect);
        connect(detect,&QPushButton::clicked,&dialog,[&] {
            ProcessPlugin probe; QString error;
            if (!probe.load(manifest->text(),error)) { information->setText(error); return; }
            const auto found=probe.findBlender(blender->text(),error);
            if (!found) { information->setText(error); return; }
            blender->setText(found->executable);
            information->setText("Blender "+found->version.toString()+" · "+found->executable);
        });
        auto buttons=new QDialogButtonBox(QDialogButtonBox::Save|QDialogButtonBox::Cancel);
        form->addRow(buttons);
        connect(buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);
        connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
        if (dialog.exec()==QDialog::Accepted) {
            settings.setValue("import/saltimboccaManifest",manifest->text().trimmed());
            settings.setValue("import/blender",blender->text().trimmed());
            settings.setValue("import/projectPlugins",plugins->isChecked());
        }
    }

    void importFailure(const QString& error) {
        console_->append(SAGE2_LOG_ERROR,error);
        if (!importReport_.isEmpty()) { std::fprintf(stderr,"IMPORT_FAILED %s\n",error.toUtf8().constData()); QCoreApplication::exit(1); }
        else QMessageBox::warning(this,"Blender Import",error);
    }

    void startBlendImport(const QString& path) {
        if (!attached_ || playing_) { importFailure("Import requires an attached viewport outside Play mode"); return; }
        if (importer_.running()) { importFailure("A Blender import is already running"); return; }
        QSettings settings; QString error;
        const auto manifest=qEnvironmentVariable("SAGE2_SALTIMBOCCA_MANIFEST",
            settings.value("import/saltimboccaManifest",QStringLiteral(SAGE2_SALTIMBOCCA_MANIFEST)).toString());
        if (!importer_.load(manifest,error)) { importFailure(error); return; }
        const auto blender=importer_.findBlender(qEnvironmentVariable("SAGE2_BLENDER",settings.value("import/blender").toString()),error);
        if (!blender) { importFailure(error); return; }
        console_->append(SAGE2_LOG_INFO,"Using Blender "+blender->version.toString()+" at "+blender->executable);
        clearImportTestScene();
        const auto storage=qEnvironmentVariable("SAGE2_IMPORT_ROOT",QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)+"/imports");
        const auto job=storage+"/"+QUuid::createUuid().toString(QUuid::WithoutBraces);
        importer_.diagnostic=[this](const QString& text){console_->append(SAGE2_LOG_INFO,text);};
        importer_.finished=[this,job](bool success,const QString& staging,const QString& processError) {
            if (!success) { QDir(job).removeRecursively(); importFailure(processError); return; }
            completeBundleImport(staging,job);
        };
        if (!importer_.start(path,job+"/export",*blender,error,settings.value("import/projectPlugins",false).toBool())) {
            QDir(job).removeRecursively(); importFailure(error);
        }
    }

    void clearImportTestScene() {
        if (!importReport_.isEmpty()) {
            std::uint32_t count{};
            session_->check(session_->graphics.scene_items(session_->engine,nullptr,0,&count),"import test scene count");
            std::vector<Sage2SceneItem> items(count);
            session_->check(session_->graphics.scene_items(session_->engine,items.data(),count,&count),"import test scene");
            for (const auto& item : items) (void)session_->core.entity_destroy(session_->engine,item.entity);
        }
    }

    void completeBundleImport(const QString& staging,const QString& job={}) {
        ImportedBundle bundle; QString hydrationError;
        // Keep handles session-local; the persisted source bundle carries
        // stable node/primitive associations rather than EnTT entity IDs.
        auto directory=staging; bool adopted=false;
        if (project_.isOpen() && !bundleFolder(staging).startsWith("Assets/")) {
            // A project owns its assets: the import becomes a folder that is saved and shared with it.
            QFile sidecar(staging+"/scene.sage_meta.json"); (void)sidecar.open(QIODevice::ReadOnly);
            const auto source=QFileInfo(QJsonDocument::fromJson(sidecar.readAll()).object()["source"].toString()).completeBaseName();
            const auto folder=sage2::project::adopt_bundle(project_.project(),staging.toStdString(),source.toStdString());
            if (!folder) {
                if (!job.isEmpty()) QDir(job).removeRecursively();
                importFailure(QString::fromStdString(folder.error())); return;
            }
            directory=QString::fromStdString(folder->string()); adopted=true;
        }
        const auto guid=freeAssetNamespace(session_->core,session_->engine,bundleNamespace(directory));
        if (!importBundle(session_->scene,session_->engine,directory,guid,bundle,hydrationError)) {
            const auto diagnostic=QString::fromUtf8(session_->info().diagnostic);
            if (!job.isEmpty()) QDir(job).removeRecursively();
            if (adopted) QDir(directory).removeRecursively();
            importFailure(hydrationError+"\n"+diagnostic); return;
        }
        for (auto it=bundle.names.cbegin();it!=bundle.names.cend();++it) names_[it.key()]=it.value();
        imports_.insert(bundle.root,directory);
        if (adopted) {
            if (!job.isEmpty()) QDir(job).removeRecursively();
            project_.refreshMetadata();
        }
        if (!importReport_.isEmpty()) {
            const unsigned stress=qEnvironmentVariableIsSet("SAGE2_IMPORT_STRESS") ?
                static_cast<unsigned>(std::clamp(qEnvironmentVariableIntValue("SAGE2_IMPORT_STRESS"),0,10)) : 2u;
            for (unsigned i=0;i<stress;++i) {
                ImportedBundle temporary; QString stressError;
                if (!importBundle(session_->scene,session_->engine,staging,guid+1000000*(i+1),temporary,stressError)) {
                    importFailure(stressError); return;
                }
                session_->check(session_->scene.unload(session_->engine,temporary.root),"import/unload stress");
            }
        }
        snapshots(); select(bundle.root);
        if (bundle.hasPreviewCamera) (void)session_->lookdev.camera_set(session_->engine,&bundle.previewCamera);
        for (const auto& warning : bundle.warnings) console_->append(SAGE2_LOG_WARNING,warning);
        console_->append(SAGE2_LOG_INFO,QString("Imported %1 scene entities with authored hierarchy and materials").arg(bundle.nodes.size()));
        Sage2RenderSettings rendering{};
        if (session_->lookdev.settings_get(session_->engine,&rendering)==SAGE2_OK) {
            rendering.render_mode=SAGE2_RENDER_MODE_PATH_TRACE; rendering.rays_per_pixel=importReport_.isEmpty() ? 1u : 4u;
            if (!importReport_.isEmpty()) rendering.debug_mode=static_cast<std::uint32_t>(qEnvironmentVariableIntValue("SAGE2_IMPORT_DEBUG"));
            (void)session_->lookdev.settings_set(session_->engine,&rendering);
        }
        if (!importReport_.isEmpty()) QTimer::singleShot(700,this,[this,root=bundle.root]{writeImportReport(root);});
    }

    void writeImportReport(Sage2Entity root) {
        const auto saved=std::filesystem::path(importReport_.toStdString()).parent_path()/"imported.sage2scene";
        if (!saveSceneTo(saved) || !openSceneFrom(saved)) { importFailure("Imported scene save/reopen failed"); return; }
        if (imports_.isEmpty()) { importFailure("No restored import group"); return; }
        root=imports_.cbegin().key();
        QJsonArray records;
        std::uint32_t count{};
        session_->check(session_->scene.nodes(session_->engine,root,nullptr,0,&count),"import report count");
        std::vector<Sage2SceneNode> nodes(count);
        session_->check(session_->scene.nodes(session_->engine,root,nodes.data(),count,&count),"import report nodes");
        for (const auto& node : nodes) {
            QJsonArray local,world;
            for (float value : node.local_matrix) local.append(value);
            for (float value : node.world_matrix) world.append(value);
            QJsonObject record{{"entity",QString::number(node.entity)},{"parent",QString::number(node.parent)},
                {"name",names_.value(node.entity)},{"node",static_cast<double>(node.node_index)},
                {"primitive",static_cast<double>(node.primitive_index)},{"local",local},{"world",world}};
            if (const auto* view=cached(node.entity)) {
                record["metadata"]=view->metadata;
                if (view->hasRenderable) {
                    record["mesh"]=QString::number(view->renderable.mesh);
                    record["material"]=QString::number(view->renderable.material);
                    Sage2MaterialParams material{};
                    session_->check(session_->lookdev.material_get(session_->engine,view->renderable.material,&material),"import report material");
                    record["base_color"]=QJsonArray{material.base_color[0],material.base_color[1],material.base_color[2]};
                }
            }
            Sage2SceneTags tags{};
            if (session_->scene.tags_get(session_->engine,node.entity,&tags)==SAGE2_OK)
                record["tags"]=QJsonObject{{"flags",static_cast<int>(tags.flags)},
                    {"collider_shape",static_cast<int>(tags.collider_shape)},{"lod_tier",static_cast<int>(tags.lod_tier)}};
            records.append(record);
        }
        const auto size=container_->size(); Sage2GraphicsFrame frame{};
        session_->check(session_->graphics.draw(session_->engine,static_cast<std::uint32_t>(size.width()),
            static_cast<std::uint32_t>(size.height()),1,&frame),"import report capture");
        const auto reportPath=std::filesystem::path(importReport_.toStdString());
        session_->capture(reportPath.parent_path()/"import_scene.ppm",frame);
        const auto info=session_->info();
        Sage2Camera camera{};
        session_->check(session_->lookdev.camera_get(session_->engine,&camera),"import report camera");
        Sage2PickResult pick{};
        session_->check(session_->viewport.pick_ray(session_->engine,0.5f,0.5f,
            static_cast<float>(size.width())/size.height(),&pick),"import report center pick");
        QJsonObject report{{"center_pick",QJsonObject{{"distance",pick.distance},{"entity",QString::number(pick.entity)}}},
            {"nodes",records},{"bundle",imports_.value(root)},
            {"camera",QJsonObject{{"position",QJsonArray{camera.position.x,camera.position.y,camera.position.z}},
                {"yaw",camera.yaw_deg},{"pitch",camera.pitch_deg},{"fov_y",camera.fov_y_deg}}},
            {"validation_errors",static_cast<double>(info.validation_errors)},
            {"validation_warnings",static_cast<double>(info.validation_warnings)}};
        QFile file(importReport_);
        if (!file.open(QIODevice::WriteOnly) || file.write(QJsonDocument(report).toJson())<0) { importFailure("Cannot write import report"); return; }
        std::puts("PASS Blender process import and C11 scene hydration");
        QCoreApplication::exit(0);
    }

    void importGltfDialog() {
        if (!attached_) return;
        const QString path = QFileDialog::getOpenFileName(this, "Import 3D Mesh (glTF / GLB / OBJ)", {}, "3D Meshes (*.glb *.gltf *.obj)");
        if (path.isEmpty()) return;
        const QByteArray utf8 = path.toUtf8();
        const Sage2StringView view{utf8.constData(), static_cast<std::uint32_t>(utf8.size()), 0};
        const Sage2AssetGuid guid = 0x53414745474C0000ULL + static_cast<std::uint64_t>(++importedGltf_);
        Sage2AssetHandle mh{}, math{};
        if (session_->lookdev.load_gltf_mesh(session_->engine, guid, view, &mh, &math) != SAGE2_OK) {
            console_->append(SAGE2_LOG_ERROR, QString("glTF import failed: %1").arg(QString::fromUtf8(session_->info().diagnostic)));
            return;
        }
        Sage2Entity ent{};
        if (session_->core.entity_create(session_->engine, &ent) == SAGE2_OK) {
            Sage2Transform t{}; t.rotation.w = 1.0f; t.scale = {1, 1, 1};
            (void)session_->core.transform_set(session_->engine, ent, &t);
            const Sage2Renderable r{mh, math};
            (void)session_->core.renderable_set(session_->engine, ent, &r);
            names_[ent] = QFileInfo(path).baseName();
            snapshots();
            select(ent);
            console_->append(SAGE2_LOG_INFO, QString("Imported glTF mesh %1").arg(path));
        }
    }

    void loadSkyboxDialog() {
        if (!attached_) return;
        const QString path = QFileDialog::getOpenFileName(this, "Load Equirectangular HDR Skybox", {}, "Radiance HDR (*.hdr)");
        if (path.isEmpty()) return;
        const QByteArray utf8 = path.toUtf8();
        const Sage2StringView view{utf8.constData(), static_cast<std::uint32_t>(utf8.size()), 0};
        if (session_->lookdev.load_skybox_hdr(session_->engine, view) != SAGE2_OK) {
            console_->append(SAGE2_LOG_ERROR, QString("HDR load failed: %1").arg(QString::fromUtf8(session_->info().diagnostic)));
            return;
        }
        console_->append(SAGE2_LOG_INFO, QString("Loaded HDR skybox: %1").arg(path));
    }

    void hotReloadShaders() {
        if (!attached_) return;
        if (session_->lookdev.reload_shaders(session_->engine) != SAGE2_OK) {
            console_->append(SAGE2_LOG_ERROR, QString("Shader reload failed (previous pipeline retained): %1")
                .arg(QString::fromUtf8(session_->info().diagnostic)));
            return;
        }
        console_->append(SAGE2_LOG_INFO, "Hot-reloaded M1 Look-Dev shaders cleanly.");
    }

    void make_viewport() {
        viewport_ = new Viewport(*this);
        viewport_->setVulkanInstance(&instance_);
        container_ = QWidget::createWindowContainer(viewport_);
        container_->setMinimumSize(360, 280);
        container_->setFocusPolicy(Qt::StrongFocus);
        frameLayout_->addWidget(container_);
    }

    void replace_viewport() {
        detach();
        delete container_;
        container_ = nullptr;
        viewport_ = nullptr;
        make_viewport();
    }

    void updateStats(const Sage2GraphicsFrame& frame, QSize size) {
        ++fpsFrames_;
        if (fpsClock_.elapsed() >= 500) {
            fps_ = fpsFrames_ * 1000.0 / static_cast<double>(fpsClock_.restart());
            fpsFrames_ = 0;
        }
        if (ticks_ % 15) return;
        const auto info = session_->info();
        resolution_->setText(QString("%1 × %2").arg(size.width()).arg(size.height()));
        drawPill_->set(theme::material, QString("%1 draws").arg(frame.draw_count));
        fpsLabel_->setText(fps_ > 0 ? QString("%1 fps · %2 ms").arg(fps_, 0, 'f', 0).arg(1000.0 / fps_, 0, 'f', 1) : QString());
        device_->setText(graphicsDescription(info));
        if (!info.validation_enabled) validation_->set(theme::textFaint, "Validation off");
        else if (info.validation_errors) validation_->set(theme::error, QString("%1 validation errors").arg(info.validation_errors));
        else if (info.validation_warnings) validation_->set(theme::warning, QString("%1 validation warnings").arg(info.validation_warnings));
        else validation_->set(theme::ok, "Validation clean");
        if (rendererDock_->isVisible()) {
            rendererPanel_->refresh(info, size, fps_, frame.draw_count);
            Sage2LookDevStats st{};
            if (session_->lookdev.stats_get(session_->engine, &st) == SAGE2_OK) {
                renderSettings_->refreshStats(st);
                Sage2RenderSettings rs{};
                if (session_->lookdev.settings_get(session_->engine, &rs) == SAGE2_OK &&
                    (rs.render_mode == SAGE2_RENDER_MODE_VISBUF || rs.render_mode == SAGE2_RENDER_MODE_HYBRID_RT_ON)) {
                    Sage2VisBufStats vst{};
                    if (session_->visbuf.stats_get(session_->engine, &vst) == SAGE2_OK) {
                        renderSettings_->refreshVisBufStats(vst);
                    }
                    Sage2LightingCaps lcaps{};
                    Sage2LightingStats lst{};
                    if (session_->lighting.caps_get(session_->engine, &lcaps) == SAGE2_OK &&
                        session_->lighting.stats_get(session_->engine, &lst) == SAGE2_OK) {
                        renderSettings_->refreshLightingStats(lcaps, lst);
                    }
                    const bool rtOn = (rs.render_mode == SAGE2_RENDER_MODE_HYBRID_RT_ON) || (lst.rt_active != 0u);
                    crumb_->setText(QString("<span style='color:#d9dbe1; font-weight:600'>%1</span>"
                                            "<span style='color:#62666f'>&nbsp;&nbsp;/&nbsp;&nbsp;%2 · %3M tris · %4 lights · %5 realloc</span>")
                                        .arg(lst.active_lights > 0 ? "Firelit Courtyard (M7)" : "20M Courtyard (M6)")
                                        .arg(rtOn ? "Hybrid RT ON" : "Hybrid RT OFF")
                                        .arg(static_cast<double>(vst.total_virtual_triangles) / 1e6, 0, 'f', 1)
                                        .arg(lst.active_lights).arg(lst.rt_switch_reallocs));
                } else if (session_->lookdev.settings_get(session_->engine, &rs) == SAGE2_OK && rs.render_mode == SAGE2_RENDER_MODE_PATH_TRACE) {
                    crumb_->setText(QString("<span style='color:#d9dbe1; font-weight:600'>%1</span>"
                                            "<span style='color:#62666f'>&nbsp;&nbsp;/&nbsp;&nbsp;Path Trace · %2 spp · %3 ms</span>")
                                        .arg(sceneTitle().toHtmlEscaped()).arg(st.accumulated_frames).arg(st.last_frame_ms, 0, 'f', 1));
                } else {
                    crumb_->setText(QString("<span style='color:#d9dbe1; font-weight:600'>%1</span>"
                                            "<span style='color:#62666f'>&nbsp;&nbsp;/&nbsp;&nbsp;Clip-space preview</span>").arg(sceneTitle().toHtmlEscaped()));
                }
            }
            if (telemetryPanel_) {
                Sage2FramePacingStats pacing{};
                Sage2RenderGraphStats rg{};
                Sage2MemoryStats mem{};
                Sage2QueueCaps qcaps{};
                Sage2JobStats jst{};
                std::uint32_t passCount = 0;
                (void)session_->telemetry.frame_pacing(session_->engine, &pacing);
                (void)session_->telemetry.render_graph_stats(session_->engine, &rg);
                (void)session_->telemetry.memory_stats(session_->engine, &mem);
                (void)session_->telemetry.queue_caps(session_->engine, &qcaps);
                (void)session_->telemetry.job_stats(session_->engine, &jst);
                std::vector<Sage2GpuPassTiming> passes;
                if (session_->telemetry.pass_timings(session_->engine, nullptr, 0, &passCount) == SAGE2_OK && passCount > 0) {
                    passes.resize(passCount);
                    (void)session_->telemetry.pass_timings(session_->engine, passes.data(), passCount, &passCount);
                }
                telemetryPanel_->refresh(pacing, rg, mem, qcaps, jst, passes);
            }
        }
        if (worldOpen_) updateWorldCrumb();
    }

    // A self-test that stands still says where, instead of running silently into the time limit of its caller.
    static constexpr unsigned kSeen = 1, kAttached = 2, kClosed = 4;
    void watch() {
        watchdog_ = std::thread([this] {
            unsigned last = ~0u, tenths = 0;
            while (!done_) {
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
                if (const unsigned now = progress_; now != last) { last = now; tenths = 0; continue; }
                if (++tenths < 900) continue; // one step of a self-test never takes this long
                const unsigned stage = stage_;
                std::fprintf(stderr, "SAGE Lab: the self-test stood still for 90 s after tick %u: window %s, viewport %s%s\n", last,
                    stage & kSeen ? "visible" : "not visible", stage & kAttached ? "attached" : "not attached",
                    stage & kClosed ? ", closed but still running" : "");
                std::fflush(stderr);
                std::_Exit(3);
            }
        });
    }

    void tick() {
        try {
            progress_ = ++ticks_;
            if (test_ && ticks_ == 15) {
                // Property editor → C11 transform, then undo restores the original.
                inspector_->positionField(0)->setValue(.125);
                Sage2Transform actual{};
                session_->check(session_->core.transform_get(session_->engine, selected_, &actual), "property editor roundtrip");
                if (actual.position.x != .125f) throw std::runtime_error("Inspector did not update C11 transform");
                commitEdit();
                undo_.undo();
                session_->check(session_->core.transform_get(session_->engine, selected_, &actual), "undo roundtrip");
                if (actual.position.x != 0.f) throw std::runtime_error("Undo did not restore C11 transform");
                snapshots();
            }
            if (test_ && ticks_ == 35) resize(1560, 980);
            if (test_ && ticks_ == 40) { workspaces_->setCurrent(Sculpt); switchWorkspace(Sculpt); }
            if (test_ && ticks_ == 45) { workspaces_->setCurrent(LookDev); switchWorkspace(LookDev); }
            if (test_ && ticks_ == 55) { workspaces_->setCurrent(Layout); switchWorkspace(Layout); }
            if (test_ && ticks_ == 60) showMinimized();
            if (test_ && ticks_ == 67) showNormal();
            if (test_ && ticks_ == 90) replace_viewport();
            // Someone at the machine may hide this window while a self-test runs ("Hide Others" is enough): it draws all
            // the same. Only --self-test does not, since pausing out of sight is what it looks at.
            if (viewport_->isExposed()) hiddenClock_.invalidate();
            else if (!hiddenClock_.isValid()) hiddenClock_.start();
            const bool unseen = automated() && !test_ && viewport_->isVisible() && !isMinimized() && (attached_ || hiddenClock_.elapsed() > 500);
            stage_ = (viewport_->isExposed() ? kSeen : 0u) | (attached_ ? kAttached : 0u);
            if (!viewport_->isExposed() && !unseen) {
                if (splash_ && (isMinimized() || hiddenClock_.elapsed() > 2000)) splash_.reset();
                if (attached_) {
                    Sage2GraphicsFrame frame{};
                    session_->check(session_->graphics.draw(session_->engine, 0, 0, 0, &frame), "Qt hidden suspension");
                    ++suspended_;
                    playClock_.restart(); // Play pauses while nothing can be drawn
                }
                if (automated() && hiddenClock_.elapsed() > 20000)
                    throw std::runtime_error("The self-test waited 20 s for its window to appear: is it hidden, minimized or the screen locked?");
                return;
            }
            if (!attached_) {
                const auto surface = QVulkanInstance::surfaceForWindow(viewport_);
                if (!surface) throw std::runtime_error("Qt returned no Vulkan surface");
                session_->check(session_->graphics.attach_surface(session_->engine, reinterpret_cast<std::uint64_t>(surface)), "Qt attach");
                attached_ = true;
                snapshots();
                if (!test_ && !showcaseBooted_) {
                    showcaseBooted_ = true;
                    if (splash_) splash_->advance(88, tr("Loading the scene…"));
                    if (m7Test_) {
                        session_->check(session_->lighting.build_firelit_courtyard_showcase(session_->engine, 20u), "M7 Qt build firelit courtyard");
                        Sage2RenderSettings rs{};
                        if (session_->lookdev.settings_get(session_->engine, &rs) == SAGE2_OK) renderSettings_->setSettings(rs);
                        Sage2LightingSettings ls{};
                        if (session_->lighting.settings_get(session_->engine, &ls) == SAGE2_OK) renderSettings_->setLightingSettings(ls);
                    } else if (m6Test_) {
                        session_->check(session_->visbuf.build_courtyard_showcase(session_->engine, 20u), "M6 Qt build 20M courtyard");
                        Sage2VisBufSettings vbs{};
                        session_->check(session_->visbuf.settings_get(session_->engine, &vbs), "M6 Qt settings get");
                        vbs.vram_page_budget_bytes = 4u * 1024u * 1024u;
                        vbs.eviction_grace_frames = 3u;
                        vbs.max_uploads_per_frame = 12u;
                        session_->check(session_->visbuf.settings_set(session_->engine, &vbs), "M6 Qt settings set");
                        Sage2RenderSettings rs{};
                        if (session_->lookdev.settings_get(session_->engine, &rs) == SAGE2_OK) renderSettings_->setSettings(rs);
                    } else if (m2Test_ || m3Test_) loadGlassDragonShowcase();
                    else loadShowcaseScene();
                    if (splash_) splash_->advance(96, tr("Rendering the first frame…"));
                    if (const auto path = argument("--project"); !path.isEmpty()) QTimer::singleShot(0, this, [this, path] { openProject(path); });
                }
            }
            if (m7Test_ && attached_) {
                if (ticks_ == 14) captureRequested_ = true; // editor_m7_rtoff.ppm
                if (ticks_ == 16) {
                    session_->check(session_->lighting.set_rt_enabled(session_->engine, 1u), "M7 Qt enable RT");
                    Sage2RenderSettings rs{};
                    if (session_->lookdev.settings_get(session_->engine, &rs) == SAGE2_OK) renderSettings_->setSettings(rs);
                    Sage2LightingSettings ls{};
                    if (session_->lighting.settings_get(session_->engine, &ls) == SAGE2_OK) renderSettings_->setLightingSettings(ls);
                }
                if (ticks_ == 28) captureRequested_ = true; // editor_m7_rton.ppm
                if (ticks_ == 30) {
                    Sage2LightingSettings ls{};
                    session_->check(session_->lighting.settings_get(session_->engine, &ls), "M7 Qt pbr get");
                    ls.debug_mode = SAGE2_LIGHTING_DEBUG_PBR_VALIDATOR;
                    session_->check(session_->lighting.settings_set(session_->engine, &ls), "M7 Qt pbr set");
                    renderSettings_->setLightingSettings(ls);
                }
                if (ticks_ == 34) captureRequested_ = true; // editor_m7_pbr_validator.ppm
                if (ticks_ >= 37) {
                    const auto ginfo = session_->info();
                    Sage2LightingCaps lcaps{};
                    Sage2LightingStats lst{};
                    Sage2FramePacingStats pacing{};
                    session_->check(session_->lighting.caps_get(session_->engine, &lcaps), "M7 Qt caps");
                    session_->check(session_->lighting.stats_get(session_->engine, &lst), "M7 Qt stats");
                    session_->check(session_->telemetry.frame_pacing(session_->engine, &pacing), "M7 Qt pacing");
                    renderSettings_->refreshLightingStats(lcaps, lst);
                    if (ginfo.validation_errors || ginfo.validation_warnings)
                        throw std::runtime_error("M7 Qt Vulkan validation errors/warnings");
                    if (lst.rt_switch_reallocs != 0u || lst.rt_mode_switches < 1u ||
                        lst.active_lights < 30u || lst.active_probes == 0u)
                        throw std::runtime_error("M7 Qt Hybrid Lighting assertions failed");
                    std::filesystem::create_directories(captures_);
                    if (auto* f = std::fopen((captures_ / "m7_editor_result.json").string().c_str(), "w")) {
                        std::fprintf(f, "{\"device\":\"%s\",\"frames\":%llu,\"compute_bvh_rt\":%u,\"rt_active\":%u,\"rt_mode_switches\":%u,\"rt_switch_reallocs\":%u,\"active_lights\":%u,\"active_probes\":%u,\"gpu_p50_ms\":%.3f,\"validation_errors\":%llu,\"validation_warnings\":%llu}\n",
                            ginfo.device_name, static_cast<unsigned long long>(ginfo.frames),
                            lcaps.compute_bvh_rt_active, lst.rt_active, lst.rt_mode_switches, lst.rt_switch_reallocs,
                            lst.active_lights, lst.active_probes, pacing.gpu_p50_ms,
                            static_cast<unsigned long long>(ginfo.validation_errors),
                            static_cast<unsigned long long>(ginfo.validation_warnings));
                        std::fclose(f);
                    }
                    std::puts("PASS Qt M7 Hybrid Lighting & Live RT Toggle Showcase (strictly via C11 Sage2LightingApi)");
                    std::fflush(stdout);
                    timer_.stop();
                    close();
                    QApplication::quit();
                    return;
                }
            }
            if (m6Test_ && attached_) {
                if (ticks_ == 14) captureRequested_ = true; // editor_m6_lit.ppm
                if (ticks_ == 18) {
                    Sage2VisBufSettings vbs{};
                    session_->check(session_->visbuf.settings_get(session_->engine, &vbs), "M6 Qt tighten get");
                    vbs.vram_page_budget_bytes = 1536u * 1024u;
                    session_->check(session_->visbuf.settings_set(session_->engine, &vbs), "M6 Qt tighten set");
                    Sage2Camera cam{};
                    session_->check(session_->lookdev.camera_get(session_->engine, &cam), "M6 Qt cam away");
                    cam.position = {0.0f, 14.0f, 42.0f};
                    cam.yaw_deg = 180.0f;
                    cam.pitch_deg = 15.0f;
                    session_->check(session_->lookdev.camera_set(session_->engine, &cam), "M6 Qt cam away set");
                }
                if (ticks_ == 25) {
                    Sage2Camera cam{};
                    session_->check(session_->lookdev.camera_get(session_->engine, &cam), "M6 Qt cam back");
                    cam.position = {0.0f, 5.2f, 18.5f};
                    cam.yaw_deg = 0.0f;
                    cam.pitch_deg = 9.0f;
                    session_->check(session_->lookdev.camera_set(session_->engine, &cam), "M6 Qt cam back set");
                    Sage2VisBufSettings vbs{};
                    session_->check(session_->visbuf.settings_get(session_->engine, &vbs), "M6 Qt dbg get");
                    vbs.vram_page_budget_bytes = 4u * 1024u * 1024u;
                    vbs.debug_mode = SAGE2_VISBUF_DEBUG_CLUSTERS;
                    session_->check(session_->visbuf.settings_set(session_->engine, &vbs), "M6 Qt dbg clusters");
                    renderSettings_->setVisBufDebugMode(SAGE2_VISBUF_DEBUG_CLUSTERS);
                }
                if (ticks_ == 31) captureRequested_ = true; // editor_m6_clusters.ppm
                if (ticks_ >= 34) {
                    const auto ginfo = session_->info();
                    Sage2VisBufStats vst{};
                    Sage2RenderGraphStats rg{};
                    Sage2FramePacingStats pacing{};
                    session_->check(session_->visbuf.stats_get(session_->engine, &vst), "M6 Qt stats");
                    session_->check(session_->telemetry.render_graph_stats(session_->engine, &rg), "M6 Qt rg");
                    session_->check(session_->telemetry.frame_pacing(session_->engine, &pacing), "M6 Qt pacing");
                    renderSettings_->refreshVisBufStats(vst);
                    if (ginfo.validation_errors || ginfo.validation_warnings)
                        throw std::runtime_error("M6 Qt Vulkan validation errors/warnings");
                    if (vst.total_virtual_triangles < 20000000ULL || vst.pages_evicted == 0u ||
                        vst.pass1_visible_clusters == 0u || vst.vram_resident_bytes > vst.vram_page_pool_bytes ||
                        rg.load_continuations == 0u)
                        throw std::runtime_error("M6 Qt VisBuf assertions failed");
                    std::filesystem::create_directories(captures_);
                    if (auto* f = std::fopen((captures_ / "m6_editor_result.json").string().c_str(), "w")) {
                        std::fprintf(f, "{\"device\":\"%s\",\"frames\":%llu,\"virtual_tris\":%llu,\"instances\":%u,\"total_pages\":%u,\"resident_pages\":%u,\"streamed_in\":%llu,\"evicted\":%llu,\"pass1_vis\":%u,\"hw_clusters\":%u,\"sw_clusters\":%u,\"decals\":%u,\"hiz_mips\":%u,\"load_continuations\":%u,\"gpu_p50_ms\":%.3f,\"validation_errors\":%llu,\"validation_warnings\":%llu}\n",
                            ginfo.device_name, static_cast<unsigned long long>(ginfo.frames),
                            static_cast<unsigned long long>(vst.total_virtual_triangles),
                            vst.total_instances, vst.total_pages, vst.resident_pages,
                            static_cast<unsigned long long>(vst.pages_streamed_in),
                            static_cast<unsigned long long>(vst.pages_evicted),
                            vst.pass1_visible_clusters, vst.hw_raster_clusters, vst.sw_raster_clusters,
                            vst.active_decals, vst.hiz_mip_count, rg.load_continuations,
                            pacing.gpu_p50_ms,
                            static_cast<unsigned long long>(ginfo.validation_errors),
                            static_cast<unsigned long long>(ginfo.validation_warnings));
                        std::fclose(f);
                    }
                    std::puts("PASS Qt M6 20M-Poly Visibility Buffer Showcase (strictly via C11 Sage2VisBufApi)");
                    std::fflush(stdout);
                    timer_.stop();
                    close();
                    QApplication::quit();
                    return;
                }
            }
            if (m5Test_ && attached_) {
                if (ticks_ == 8) {
                    rendererDock_->setCurrent(1); // Telemetry (M5) page
                }
                if (ticks_ == 24) captureRequested_ = true;
                if (ticks_ >= 30) {
                    const auto ginfo = session_->info();
                    Sage2FramePacingStats pacing{};
                    Sage2RenderGraphStats rg{};
                    Sage2MemoryStats mem{};
                    Sage2QueueCaps qcaps{};
                    Sage2JobStats jst{};
                    session_->check(session_->telemetry.frame_pacing(session_->engine, &pacing), "M5 editor pacing");
                    session_->check(session_->telemetry.render_graph_stats(session_->engine, &rg), "M5 editor rg");
                    session_->check(session_->telemetry.memory_stats(session_->engine, &mem), "M5 editor mem");
                    session_->check(session_->telemetry.queue_caps(session_->engine, &qcaps), "M5 editor qcaps");
                    session_->check(session_->telemetry.job_stats(session_->engine, &jst), "M5 editor jobs");
                    std::uint32_t passCount = 0;
                    session_->check(session_->telemetry.pass_timings(session_->engine, nullptr, 0, &passCount), "M5 editor pass count");
                    std::vector<Sage2GpuPassTiming> passes(passCount);
                    if (passCount > 0) {
                        session_->check(session_->telemetry.pass_timings(session_->engine, passes.data(), passCount, &passCount), "M5 editor passes");
                    }
                    telemetryPanel_->refresh(pacing, rg, mem, qcaps, jst, passes);

                    std::uint32_t gJsonLen = 0, tJsonLen = 0;
                    session_->check(session_->telemetry.export_graph_json(session_->engine, nullptr, 0, &gJsonLen), "M5 graph json len");
                    std::string gJson(gJsonLen, '\0');
                    session_->check(session_->telemetry.export_graph_json(session_->engine, gJson.data(), gJsonLen, &gJsonLen), "M5 graph json");
                    session_->check(session_->telemetry.export_trace_json(session_->engine, nullptr, 0, &tJsonLen), "M5 trace json len");
                    std::string tJson(tJsonLen, '\0');
                    session_->check(session_->telemetry.export_trace_json(session_->engine, tJson.data(), tJsonLen, &tJsonLen), "M5 trace json");

                    if (ginfo.validation_errors || ginfo.validation_warnings)
                        throw std::runtime_error("M5 Qt Vulkan validation errors/warnings");
                    if (rg.pass_count < 3 || passCount < 3 || pacing.sample_count < 10 || mem.vma_usage_bytes == 0 ||
                        jst.worker_count == 0 || telemetryPanel_->passRowCount() < 3)
                        throw std::runtime_error("M5 Qt telemetry assertions failed");

                    std::filesystem::create_directories(captures_);
                    if (auto* fg = std::fopen((captures_ / "m5_editor_graph.json").string().c_str(), "w")) {
                        std::fwrite(gJson.c_str(), 1, std::strlen(gJson.c_str()), fg);
                        std::fclose(fg);
                    }
                    if (auto* ft = std::fopen((captures_ / "m5_editor_trace.json").string().c_str(), "w")) {
                        std::fwrite(tJson.c_str(), 1, std::strlen(tJson.c_str()), ft);
                        std::fclose(ft);
                    }
                    if (auto* f = std::fopen((captures_ / "m5_editor_result.json").string().c_str(), "w")) {
                        std::fprintf(f, "{\"device\":\"%s\",\"frames\":%llu,\"rg_passes\":%u,\"rg_barriers\":%u,\"pass_timings\":%u,\"cpu_p50_ms\":%.3f,\"gpu_p50_ms\":%.3f,\"vma_bytes\":%llu,\"workers\":%u,\"has_timestamps\":%u,\"validation_errors\":%llu,\"validation_warnings\":%llu}\n",
                            ginfo.device_name, static_cast<unsigned long long>(ginfo.frames),
                            rg.pass_count, rg.barrier_count, passCount,
                            pacing.cpu_p50_ms, pacing.gpu_p50_ms,
                            static_cast<unsigned long long>(mem.vma_usage_bytes),
                            jst.worker_count, qcaps.has_timestamps,
                            static_cast<unsigned long long>(ginfo.validation_errors),
                            static_cast<unsigned long long>(ginfo.validation_warnings));
                        std::fclose(f);
                    }
                    std::puts("PASS Qt M5 Live Telemetry Dock (RenderGraph + Hardware GPU Timestamps + VMA + JobSystem via C11 ABI)");
                    timer_.stop();
                    close();
                    return;
                }
            }
            if (m4Test_ && attached_) {
                if (ticks_ == 10) {
                    const Sage2Entity roadEnt = spawnSplineMesh(SAGE2_SPLINE_EXTRUDE_ROAD);
                    const Sage2Entity tubeEnt = spawnSplineMesh(SAGE2_SPLINE_EXTRUDE_TUBE);
                    if (roadEnt == SAGE2_INVALID_ENTITY || tubeEnt == SAGE2_INVALID_ENTITY)
                        throw std::runtime_error("M4 editor failed to spawn spline road/tube");
                    select(roadEnt);
                    setTool(Tool::Move);
                    hoveredAxis_ = SAGE2_GIZMO_AXIS_Y;
                    syncViewportOverlay();

                    Sage2AtmosphereSettings atmo{};
                    session_->check(session_->atmosphere.settings_get(session_->engine, &atmo), "M4 editor atmo get");
                    atmo.enabled = 1u;
                    atmo.dither_enabled = 1u;
                    atmo.sun_azimuth_deg = 25.0f;
                    atmo.sun_elevation_deg = 26.0f;
                    atmo.sun_intensity = 22.0f;
                    atmo.aerial_strength = 0.85f;
                    session_->check(session_->atmosphere.settings_set(session_->engine, &atmo), "M4 editor atmo day");
                    renderSettings_->setAtmosphereSettings(atmo);

                    Sage2Camera cam{};
                    session_->check(session_->lookdev.camera_get(session_->engine, &cam), "M4 editor cam");
                    cam.position = {0.0f, 2.15f, 5.45f};
                    cam.yaw_deg = 0.0f;
                    cam.pitch_deg = -14.0f;
                    session_->check(session_->lookdev.camera_set(session_->engine, &cam), "M4 editor cam set");

                    Sage2RenderSettings rs{};
                    session_->check(session_->lookdev.settings_get(session_->engine, &rs), "M4 editor rs");
                    rs.exposure_ev = -0.55f;
                    rs.sky_intensity = 1.0f;
                    session_->check(session_->lookdev.settings_set(session_->engine, &rs), "M4 editor rs set");
                    renderSettings_->setSettings(rs);

                    hudEnabled_ = true;
                    renderSettings_->setHudEnabled(true);
                    refreshGpuHud();
                }
                if (ticks_ == 24) captureRequested_ = true; // editor_m4_day.ppm
                if (ticks_ == 28) {
                    session_->check(session_->lookdev.reload_shaders(session_->engine), "M4 editor shader hot-reload");
                    Sage2AtmosphereSettings atmo{};
                    session_->check(session_->atmosphere.settings_get(session_->engine, &atmo), "M4 editor atmo get sunset");
                    atmo.sun_azimuth_deg = 172.0f;
                    atmo.sun_elevation_deg = 4.0f;
                    atmo.sun_intensity = 24.0f;
                    atmo.mie_anisotropy = 0.84f;
                    session_->check(session_->atmosphere.settings_set(session_->engine, &atmo), "M4 editor atmo sunset");
                    renderSettings_->setAtmosphereSettings(atmo);

                    Sage2Camera cam{};
                    session_->check(session_->lookdev.camera_get(session_->engine, &cam), "M4 editor sunset cam");
                    cam.position = {0.0f, 1.55f, 5.20f};
                    cam.pitch_deg = -4.0f;
                    session_->check(session_->lookdev.camera_set(session_->engine, &cam), "M4 editor sunset cam set");
                    refreshGpuHud();
                }
                if (ticks_ == 42) captureRequested_ = true; // editor_m4_sunset.ppm
                if (ticks_ >= 46) {
                    const auto ginfo = session_->info();
                    Sage2LookDevStats st{};
                    session_->check(session_->lookdev.stats_get(session_->engine, &st), "M4 editor stats");
                    std::uint32_t hudShapes = 0, hudGlyphs = 0;
                    session_->check(session_->overlay.stats_get(session_->engine, &hudShapes, &hudGlyphs), "M4 editor hud stats");
                    if (ginfo.validation_errors || ginfo.validation_warnings)
                        throw std::runtime_error("M4 Qt Vulkan validation errors/warnings");
                    if (st.shader_reloads < 1 || splineSpawnCount_ < 2 || hudShapes < 3 || hudGlyphs < 20)
                        throw std::runtime_error("M4 Qt telemetry assertions failed");
                    std::filesystem::create_directories(captures_);
                    if (auto* f = std::fopen((captures_ / "m4_editor_result.json").string().c_str(), "w")) {
                        std::fprintf(f, "{\"device\":\"%s\",\"frames\":%llu,\"splines_spawned\":%u,\"shader_reloads\":%u,\"hud_shapes\":%u,\"hud_glyphs\":%u,\"validation_errors\":%llu,\"validation_warnings\":%llu}\n",
                            ginfo.device_name, static_cast<unsigned long long>(ginfo.frames),
                            splineSpawnCount_, st.shader_reloads, hudShapes, hudGlyphs,
                            static_cast<unsigned long long>(ginfo.validation_errors),
                            static_cast<unsigned long long>(ginfo.validation_warnings));
                        std::fclose(f);
                    }
                    std::puts("PASS Qt M4 Authoring Showcase (Physical Sky LUT + Dithering + RMF Spline Track/Tube + GPU Vector HUD + Hot-Reload)");
                    timer_.stop();
                    close();
                    return;
                }
            }
            if (m3Test_ && attached_) {
                const auto vpSz = viewport_->size();
                const float aspect = static_cast<float>(std::max(1, vpSz.width())) / static_cast<float>(std::max(1, vpSz.height()));
                if (ticks_ == 18) {
                    // Exact SAH BVH ray-pick at center pixel -> hits Dragon_80K.obj!
                    Sage2PickResult pick{};
                    session_->check(session_->viewport.pick_ray(session_->engine, 0.50f, 0.52f, aspect, &pick), "M3 pick dragon");
                    if (pick.entity == SAGE2_INVALID_ENTITY) throw std::runtime_error("M3 ray-pick missed Glass Dragon");
                    select(pick.entity);
                    setTool(Tool::Move);
                    hoveredAxis_ = SAGE2_GIZMO_AXIS_X;
                    syncViewportOverlay();
                    ++m3Picks_;
                }
                if (ticks_ == 30) captureRequested_ = true; // gizmo_translate.ppm
                if (ticks_ == 33) {
                    // Verify 3D Gizmo X-axis drag math + QUndoStack undo round-trip!
                    Pose before{}, dragged{}, afterUndo{};
                    session_->check(session_->world.entity_transform_get(session_->engine, selected_, &before), "M3 before drag");
                    session_->check(session_->viewport.gizmo_drag_world(session_->engine, selected_,
                        SAGE2_GIZMO_MODE_TRANSLATE, SAGE2_GIZMO_AXIS_X, 0.50f, 0.50f, 0.62f, 0.50f, aspect, &dragged), "M3 gizmo drag");
                    if (dragged.position.x <= before.position.x + 0.15)
                        throw std::runtime_error("M3 gizmo X-axis drag did not translate entity +X");
                    editTransform(selected_, dragged);
                    commitEdit();
                    undo_.undo();
                    session_->check(session_->world.entity_transform_get(session_->engine, selected_, &afterUndo), "M3 after undo");
                    if (afterUndo.position.x != before.position.x)
                        throw std::runtime_error("M3 undo did not restore pre-gizmo-drag transform");
                    hoveredAxis_ = SAGE2_GIZMO_AXIS_Y;
                    setTool(Tool::Rotate);
                }
                if (ticks_ == 44) captureRequested_ = true; // gizmo_rotate.ppm
                if (ticks_ == 46) {
                    hoveredAxis_ = SAGE2_GIZMO_AXIS_Z;
                    setTool(Tool::Scale);
                }
                if (ticks_ == 56) captureRequested_ = true; // gizmo_scale.ppm
                if (ticks_ >= 59) {
                    const auto ginfo = session_->info();
                    if (ginfo.validation_errors || ginfo.validation_warnings)
                        throw std::runtime_error("M3 Qt Vulkan validation errors/warnings");
                    std::filesystem::create_directories(captures_);
                    if (auto* f = std::fopen((captures_ / "m3_result.json").string().c_str(), "w")) {
                        std::fprintf(f, "{\"device\":\"%s\",\"frames\":%llu,\"picks\":%u,\"validation_errors\":%llu,\"validation_warnings\":%llu}\n",
                            ginfo.device_name, static_cast<unsigned long long>(ginfo.frames), m3Picks_,
                            static_cast<unsigned long long>(ginfo.validation_errors),
                            static_cast<unsigned long long>(ginfo.validation_warnings));
                        std::fclose(f);
                    }
                    std::puts("PASS Qt M3 Viewport Picking, Selection Outline & 3D Gizmo (Translate/Rotate/Scale + Undo)");
                    timer_.stop();
                    close();
                    return;
                }
            }
#ifdef SAGE2_WITH_SCRIPTING
            if (playing_ && scriptHost_ && scriptHost_->is_initialized()) {
                constexpr float dt = sage2::runtime::FixedStep::dt;
                for (int steps = playClock_.advance(sage2::runtime::FixedStep::Clock::now()); steps > 0; --steps) {
                    (void)session_->core.advance_time(session_->engine, dt);
                    (void)scriptHost_->game().update(&session_->gameplay, dt);
                    (void)scriptHost_->game().fixed_update(&session_->gameplay, dt);
                }
                if (ticks_ % 4 == 0) snapshots();
            }
#endif
            if (m2Test_ && attached_) {
                if (ticks_ == 12) {
                    // Verify deterministic dual cook -> byte-for-byte identical binary manifests.
                    const auto m1 = captures_ / "manifest_a.sage2manifest";
                    const auto m2 = captures_ / "manifest_b.sage2manifest";
                    if (!cookManifestTo(m1) || !cookManifestTo(m2))
                        throw std::runtime_error("M2 editor cook failed");
                    std::ifstream f1{m1, std::ios::binary}, f2{m2, std::ios::binary};
                    std::string b1{std::istreambuf_iterator<char>{f1}, {}}, b2{std::istreambuf_iterator<char>{f2}, {}};
                    if (b1.empty() || b1 != b2) throw std::runtime_error("M2 cooked manifests are not deterministic");
                }
                if (ticks_ == 24) {
                    // Start PIE (CoreCLR v1 + Jolt MarbleController) and edit Roslyn-generated Roll Force.
                    startPlayMode(1);
                    if (!playing_) throw std::runtime_error("M2 PIE failed to start");
                    std::uint32_t stCount = 0;
                    session_->check(session_->gameplay.script_type_count(session_->engine, &stCount), "M2 script_type_count");
                    if (stCount < 1) throw std::runtime_error("Roslyn SourceGen did not register MarbleController");
                    Sage2ScriptTypeDesc td{};
                    session_->check(session_->gameplay.script_get_type(session_->engine, 0, &td), "M2 script_get_type");
                    session_->check(session_->gameplay.script_property_set_f32(session_->engine, td.type_id, 0, 29.5f), "M2 edit Roll Force");
                    Sage2InputState inp{}; inp.move_x = 1.0f;
                    session_->check(session_->gameplay.input_set(session_->engine, &inp), "M2 input_set");
                }
                if (ticks_ == 40) {
                    // Hot-reload C# v1 -> v2 while playing and verify authored Roll Force persisted!
                    hotReloadGameplay();
                    if (!playing_ || playRevision_ != 2) throw std::runtime_error("M2 hot-reload to v2 failed");
                    Sage2ScriptTypeDesc td{};
                    session_->check(session_->gameplay.script_get_type(session_->engine, 0, &td), "M2 post-reload get_type");
                    float persisted = 0.0f;
                    session_->check(session_->gameplay.script_property_get_f32(session_->engine, td.type_id, 0, &persisted), "M2 post-reload prop");
                    if (std::abs(persisted - 29.5f) > 1e-3f) throw std::runtime_error("Authored property lost across hot-reload");
                }
                if (ticks_ == 55) {
                    // Save scene, stop PIE (restore scene), reopen scene and confirm round-trip!
                    const auto sceneFile = captures_ / "m2_showcase.sage2scene";
                    if (!saveSceneTo(sceneFile)) throw std::runtime_error("M2 saveScene failed");
                    stopPlayMode();
                    if (playing_) throw std::runtime_error("M2 stopPlayMode failed");
                    if (!openSceneFrom(sceneFile)) throw std::runtime_error("M2 openScene failed");
                }
                if (ticks_ == 36 || ticks_ == 86) {
                    captureRequested_ = true;
                }
                if (ticks_ >= 90) {
                    const auto ginfo = session_->info();
                    if (ginfo.validation_errors || ginfo.validation_warnings)
                        throw std::runtime_error("M2 Qt Vulkan validation errors/warnings");
                    std::filesystem::create_directories(captures_);
                    if (auto* f = std::fopen((captures_ / "m2_result.json").string().c_str(), "w")) {
                        std::fprintf(f, "{\"device\":\"%s\",\"frames\":%llu,\"script_reloads\":%u,\"validation_errors\":%llu,\"validation_warnings\":%llu}\n",
                            ginfo.device_name, static_cast<unsigned long long>(ginfo.frames), scriptReloadCount_,
                            static_cast<unsigned long long>(ginfo.validation_errors),
                            static_cast<unsigned long long>(ginfo.validation_warnings));
                        std::fclose(f);
                    }
                    std::puts("PASS Qt M2 Authoring Loop (SQLite DB + deterministic cook + Glass Dragon OBJ + PIE + Roslyn Inspector + C# hot-reload + scene save/reopen)");
                    timer_.stop();
                    close();
                    return;
                }
            }
            if (lookdevTest_ && attached_) {
                if (ticks_ == 24) {
                    Sage2RenderSettings rs{};
                    session_->check(session_->lookdev.settings_get(session_->engine, &rs), "lookdev settings");
                    rs.debug_mode = SAGE2_DEBUG_AABB_HEATMAP;
                    session_->check(session_->lookdev.settings_set(session_->engine, &rs), "aabb debug mode");
                } else if (ticks_ == 30) {
                    Sage2RenderSettings rs{};
                    session_->check(session_->lookdev.settings_get(session_->engine, &rs), "lookdev settings");
                    rs.debug_mode = SAGE2_DEBUG_TRI_HEATMAP;
                    session_->check(session_->lookdev.settings_set(session_->engine, &rs), "tri debug mode");
                } else if (ticks_ == 36) {
                    Sage2RenderSettings rs{};
                    session_->check(session_->lookdev.settings_get(session_->engine, &rs), "lookdev settings");
                    rs.debug_mode = SAGE2_DEBUG_NORMALS;
                    session_->check(session_->lookdev.settings_set(session_->engine, &rs), "normals debug mode");
                } else if (ticks_ == 40) {
                    Sage2RenderSettings rs{};
                    session_->check(session_->lookdev.settings_get(session_->engine, &rs), "lookdev settings");
                    rs.debug_mode = SAGE2_DEBUG_ALBEDO;
                    session_->check(session_->lookdev.settings_set(session_->engine, &rs), "albedo debug mode");
                } else if (ticks_ == 44) {
                    session_->check(session_->lookdev.reload_shaders(session_->engine), "live shader hot-reload");
                    Sage2RenderSettings rs{};
                    session_->check(session_->lookdev.settings_get(session_->engine, &rs), "lookdev settings");
                    rs.debug_mode = SAGE2_DEBUG_LIT;
                    session_->check(session_->lookdev.settings_set(session_->engine, &rs), "restore lit mode");
                }
            }
            const bool suspend = isMinimized() || (test_ && ticks_ >= 60 && ticks_ < 67);
            const auto size = viewport_->size() * viewport_->devicePixelRatio();
            const bool capture = captureRequested_ ||
                (test_ && (ticks_ == 25 || ticks_ == 50 || ticks_ == 110)) ||
                (lookdevTest_ && (ticks_ == 22 || ticks_ == 26 || ticks_ == 32 || ticks_ == 38 || ticks_ == 42 || ticks_ == 54));
            if (worldOpen_) flyWorldCamera();
            Sage2GraphicsFrame frame{};
            instance_.presentAboutToBeQueued(viewport_);
            const auto status = session_->graphics.draw(session_->engine, suspend ? 0 : static_cast<std::uint32_t>(size.width()),
                suspend ? 0 : static_cast<std::uint32_t>(size.height()), capture ? 1 : 0, &frame);
            instance_.presentQueued(viewport_);
            if (status == SAGE2_GRAPHICS_SURFACE_LOST) { replace_viewport(); return; }
            session_->check(status, "Qt draw");
            if (splash_ && !frame.skipped) {
                splash_->advance(100, tr("Ready"));
                splash_.reset();
            }
            if (lookdevTest_ && !frame.skipped) {
                Sage2LookDevStats st{};
                if (session_->lookdev.stats_get(session_->engine, &st) == SAGE2_OK) lookdevFrameMs_.push_back(st.last_frame_ms);
            }
            if (frame.skipped) ++suspended_;
            else updateStats(frame, size);
            if (worldOpen_) refreshWorldPanels();
            if (fxDock_->isVisible() && (!fxClock_.isValid() || fxClock_.elapsed() > 250)) refreshEffects();
            if (m8Test_ && !frame.skipped && worldTestStep(frame)) return;
            if (projectTest_ && !frame.skipped && projectTestStep(frame)) return;
            if (capture && frame.captured_bytes && !m8Test_ && !projectTest_) {
                std::string fname = std::to_string(ticks_) + ".ppm";
                if (lookdevTest_) {
                    if (ticks_ == 22) fname = "lit.ppm";
                    else if (ticks_ == 26) fname = "aabb_heatmap.ppm";
                    else if (ticks_ == 32) fname = "tri_heatmap.ppm";
                    else if (ticks_ == 38) fname = "normals.ppm";
                    else if (ticks_ == 42) fname = "albedo.ppm";
                    else if (ticks_ == 54) fname = "reloaded_lit.ppm";
                } else if (m2Test_) {
                    fname = (ticks_ < 50) ? "marble_play.ppm" : "dragon_glass.ppm";
                } else if (m3Test_) {
                    if (ticks_ <= 35) fname = "gizmo_translate.ppm";
                    else if (ticks_ <= 48) fname = "gizmo_rotate.ppm";
                    else fname = "gizmo_scale.ppm";
                } else if (m4Test_) {
                    fname = (ticks_ < 30) ? "editor_m4_day.ppm" : "editor_m4_sunset.ppm";
                } else if (m6Test_) {
                    fname = (ticks_ < 20) ? "editor_m6_lit.ppm" : "editor_m6_clusters.ppm";
                } else if (m7Test_) {
                    if (ticks_ < 18) fname = "editor_m7_rtoff.ppm";
                    else if (ticks_ < 31) fname = "editor_m7_rton.ppm";
                    else fname = "editor_m7_pbr_validator.ppm";
                }
                const auto path = captures_ / fname;
                session_->capture(path, frame);
                console_->append(SAGE2_LOG_INFO, QString("Captured %1 × %2 viewport → %3").arg(frame.width).arg(frame.height).arg(QString::fromStdString(path.string())));
                captureRequested_ = false;
            }
            if (lookdevTest_ && ticks_ >= 56) {
                const auto ginfo = session_->info();
                Sage2LookDevStats st{};
                session_->check(session_->lookdev.stats_get(session_->engine, &st), "lookdev stats");
                if (ginfo.validation_errors || ginfo.validation_warnings)
                    throw std::runtime_error("Look-Dev validation errors/warnings detected");
                if (st.total_triangles == 0 || st.total_bvh_nodes == 0 || st.active_instances < 5 || st.shader_reloads < 1)
                    throw std::runtime_error("Look-Dev telemetry assertions failed");
                std::sort(lookdevFrameMs_.begin(), lookdevFrameMs_.end());
                auto pct = [&](double q) {
                    if (lookdevFrameMs_.empty()) return 0.0f;
                    const std::size_t idx = std::min(lookdevFrameMs_.size() - 1, static_cast<std::size_t>(q * static_cast<double>(lookdevFrameMs_.size() - 1)));
                    return lookdevFrameMs_[idx];
                };
                std::filesystem::create_directories(captures_);
                auto* f = std::fopen((captures_ / "lookdev_result.json").string().c_str(), "w");
                if (f) {
                    std::fprintf(f, "{\"device\":\"%s\",\"frames\":%llu,\"accumulated\":%llu,\"triangles\":%u,\"bvh_nodes\":%u,\"instances\":%u,\"skybox\":[%u,%u],\"shader_reloads\":%u,\"p50_ms\":%.3f,\"p95_ms\":%.3f,\"p99_ms\":%.3f,\"vma_bytes\":%llu,\"validation_errors\":%llu,\"validation_warnings\":%llu}\n",
                        ginfo.device_name, static_cast<unsigned long long>(ginfo.frames),
                        static_cast<unsigned long long>(st.accumulated_frames), st.total_triangles, st.total_bvh_nodes,
                        st.active_instances, st.skybox_width, st.skybox_height, st.shader_reloads,
                        pct(0.50), pct(0.95), pct(0.99), static_cast<unsigned long long>(ginfo.vma_bytes),
                        static_cast<unsigned long long>(ginfo.validation_errors), static_cast<unsigned long long>(ginfo.validation_warnings));
                    std::fclose(f);
                }
                std::puts("PASS Qt M1 Look-Dev Showcase (textured glTF, fog/bloom/denoise, heatmaps, live shader hot-reload)");
                timer_.stop();
                close();
            }
            if (test_ && ticks_ >= 120) {
                session_->finish(captures_, suspended_);
                if (outliner_->entityCount() != 2 || content_->assetCount() != 5 || console_->entryCount() == 0)
                    throw std::runtime_error("Qt panels did not query C11 data");
                timer_.stop();
                close();
            }
        // Not std::exception: the static .NET nethost library brings a private typeinfo
        // for it into this executable, so that handler never matches what libc++ throws.
        } catch (const std::runtime_error& e) {
            std::fprintf(stderr, "SAGE Lab: %s\n", e.what());
            timer_.stop();
            shutdown();
            QApplication::exit(1);
        }
    }

#include "world_self_test.inl"

    void shutdown() noexcept {
        splash_.reset();
        if (!session_) return;
        timer_.stop();
        importer_.finished={}; importer_.diagnostic={}; importer_.cancel();
        if (playing_) stopPlayMode();
        if (hudFont_ != SAGE2_INVALID_FONT) {
            (void)session_->overlay.destroy_font(session_->engine, hudFont_);
            hudFont_ = SAGE2_INVALID_FONT;
        }
#ifdef SAGE2_WITH_SCRIPTING
        scriptHost_.reset();
#endif
        assetDb_.close();
        if (codePanel_) codePanel_->setProject();
        project_.close();
        if (attached_) { (void)session_->graphics.detach_surface(session_->engine); attached_ = false; }
        // Qt destroys its surface before the adopted engine instance is released.
        delete container_;
        container_ = nullptr;
        viewport_ = nullptr;
        instance_.destroy();
        (void)session_->graphics.destroy(session_->engine);
        session_.reset();
        std::puts("PASS Qt shared Widgets shell, C11 docks and orderly surface/device teardown");
    }

    void closeEvent(QCloseEvent* e) override {
        if (!codePanel_->confirmClose()) { e->ignore(); return; }
        commitEdit();
        saveLayout();
        undo_.clear(); // commands must not reach an engine that is gone
        shutdown();
        stage_ |= kClosed;
        QMainWindow::closeEvent(e);
        if (automated()) QCoreApplication::exit(0); // whatever other window may still be open
    }

    // State.
    std::unique_ptr<StartupSplash> splash_;
    bool test_{}, lookdevTest_{}, m2Test_{}, m3Test_{}, m4Test_{}, m5Test_{}, m6Test_{}, m7Test_{}, m8Test_{}, attached_{}, captureRequested_{}, layoutReady_{}, showcaseBooted_{}, rightMouseHeld_{};
    bool playing_{}, hudEnabled_{};
    // Standalone project.
    static QString argument(const QString& option) {
        const auto all = QCoreApplication::arguments();
        const auto at = all.indexOf(option);
        return at > 0 && at + 1 < all.size() ? all[at + 1] : QString{};
    }
    static ProjectSession::Tools projectTools() {
        ProjectSession::Tools tools;
#ifdef SAGE2_WITH_SCRIPTING
#if defined(_WIN32)
        tools.dotnet = std::filesystem::path{SAGE2_DOTNET_ROOT} / "dotnet.exe";
#else
        tools.dotnet = std::filesystem::path{SAGE2_DOTNET_ROOT} / "dotnet";
#endif
#endif
        if (const auto config = argument("--nuget-config"); !config.isEmpty()) tools.nugetConfig = std::filesystem::absolute(config.toStdString());
        return tools;
    }
    const bool projectTest_{!argument("--project-self-test").isEmpty()};
    bool scriptsReady_{};
    bool scriptBuildQueued_{};
    int projectStep_{}, projectWait_{};
    ProjectSession project_{projectTools()};
    std::filesystem::path projectScene_;
    std::map<std::pair<std::string, std::string>, float> sceneProperties_; // script values by type and field
    unsigned projectBuilds_{};
    QLabel* projectLabel_{};
    QMenu* recentMenu_{};
    QAction *buildScripts_{}, *closeProject_{}, *openSource_{};
    CodePanel* codePanel_{};
    PanelDock* codeDock_{};
    int playRevision_{1};
    unsigned scriptReloadCount_{}, m3Picks_{}, splineSpawnCount_{};
    Sage2FontId hudFont_{SAGE2_INVALID_FONT};
    std::uint32_t hoveredAxis_{SAGE2_GIZMO_AXIS_NONE}, activeAxis_{SAGE2_GIZMO_AXIS_NONE};
    float gizmoPrevNx_{}, gizmoPrevNy_{};
    std::filesystem::path captures_, gltfPath_, hdrPath_, fontPath_;
    sage2::assetdb::AssetDatabase assetDb_;
#ifdef SAGE2_WITH_SCRIPTING
    std::unique_ptr<sage2::player::CoreClrHost> scriptHost_;
#endif
    sage2::runtime::FixedStep playClock_;
    std::vector<std::pair<Sage2Entity, Pose>> prePlaySnapshot_;
    QLibrary loader_;
    QVulkanInstance instance_;
    std::unique_ptr<Session> session_;
    ProcessPlugin importer_;
    QHash<Sage2Entity,QString> imports_;
    std::vector<std::string> lostBundles_; // imports whose folder is missing, as the scene file has them
    QString importReport_;
    Viewport* viewport_{};
    QWidget* container_{};
    QVBoxLayout* frameLayout_{};
    QTimer timer_;
    unsigned ticks_{}, suspended_{};
    int created_{}, importedGltf_{};
    std::atomic<unsigned> progress_{}, stage_{}; // read by watchdog_
    std::atomic<bool> done_{};
    std::thread watchdog_;
    QElapsedTimer fpsClock_, hiddenClock_; // hiddenClock_ runs while the viewport cannot be seen
    int fpsFrames_{};
    double fps_{};

    Sage2Entity selected_{};
    Sage2AssetGuid selectedAsset_{};
    std::vector<EntityView> entities_;
    std::vector<AssetView> assets_;
    std::vector<float> lookdevFrameMs_;
    QHash<Sage2Entity, QString> names_;
    QUndoStack undo_;
    struct { Sage2Entity entity{}; Pose before{}; bool active{}; } edit_;
    Tool tool_{Tool::Select};
    int workspace_{Layout};
    QHash<int, QByteArray> states_;

    // Streamed world.
    struct LiveOverride { WorldOverrideView view; std::uint64_t engineId{}; };
    bool worldOpen_{}, brushArmed_{}, stayAboveGround_{true};
    QString worldFile_;
    QHash<QString, std::vector<LiveOverride>> worldLayers_; // per world file, in application order
    quint64 nextOverrideKey_{1};
    std::vector<Sage2WorldPosition> foci_;
    std::optional<Sage2WorldSettings> worldSettings_; // carried over to the next world opened
    Sage2WorldSettings worldDefaults_{};
    Sage2Camera sceneCamera_{};
    std::uint32_t sceneRenderMode_{};
    Sage2WorldStats worldStats_{};
    std::vector<Sage2WorldNodeInfo> worldNodes_;
    QSet<int> flyKeys_;
    double flySpeed_{24.0}, worldUiMs_{}, worldUiMaxMs_{}, worldUiSumMs_{};
    std::uint64_t worldUiFrames_{};
    QElapsedTimer flyClock_, worldClock_;
    qint64 poseAt_{}, statsAt_{}, nodesAt_{};
    bool poseDirty_{};
    Sage2WorldPosition shownEye_{};
    Sage2Camera shownLens_{};
    WorldMap::Click worldMapClick_{WorldMap::Click::Teleport};
    Sage2WorldCookResult cooked_{};
    double lastCookSeconds_{};

    // Widgets.
    Outliner* outliner_{};
    Inspector* inspector_{};
    ContentBrowser* content_{};
    MaterialLibrary* library_{};
    Console* console_{};
    RendererPanel* rendererPanel_{};
    RenderSettingsPanel* renderSettings_{};
    TelemetryPanel* telemetryPanel_{};
    GameplayPanel* gameplayPanel_{};
    SculptShelf* shelf_{};
    SculptTools* sculptTools_{};
    WorldPanel* worldPanel_{};
    WorldStreamPanel* worldStream_{};
    PanelDock *outlinerDock_{}, *rendererDock_{}, *inspectorDock_{}, *libraryDock_{}, *browserDock_{}, *sculptDock_{}, *shelfDock_{}, *worldDock_{}, *partitionDock_{}, *fxDock_{};
    FxPanel* fxPanel_{};
    QElapsedTimer fxClock_;
    bool fxSearchPath_{};
    std::uint32_t fxReloads_{};
    std::vector<PanelDock*> docks_;
    Segmented* workspaces_{};
    std::array<QToolButton*, 5> railButtons_{};
    QLabel *status_{}, *device_{}, *fpsLabel_{}, *resolution_{}, *crumb_{};
    StatusPill *validation_{}, *drawPill_{};
};

bool Viewport::event(QEvent* event) {
    if (event->type() == QEvent::PlatformSurface &&
        static_cast<QPlatformSurfaceEvent*>(event)->surfaceEventType() == QPlatformSurfaceEvent::SurfaceAboutToBeDestroyed)
        lab_.detach();
    return QWindow::event(event);
}

void Viewport::keyPressEvent(QKeyEvent* e) { lab_.viewportKey(e); }
void Viewport::keyReleaseEvent(QKeyEvent* e) { lab_.viewportKeyReleased(e); }

void Viewport::mousePressEvent(QMouseEvent* e) {
    requestActivate();
    if (e->button() == Qt::RightButton || e->button() == Qt::MiddleButton) {
        dragging_ = true;
        dragButton_ = e->button();
        lastPos_ = e->position();
        if (e->button() == Qt::RightButton) lab_.setRightMouseHeld(true);
    } else if (e->button() == Qt::LeftButton) {
        const float w = static_cast<float>(std::max(1, width()));
        const float h = static_cast<float>(std::max(1, height()));
        lab_.viewportLeftPress(static_cast<float>(e->position().x()) / w,
                               static_cast<float>(e->position().y()) / h, w / h);
    }
}

void Viewport::mouseMoveEvent(QMouseEvent* e) {
    if (dragging_) {
        const QPointF delta = e->position() - lastPos_;
        lastPos_ = e->position();
        lab_.viewportMouseDrag(dragButton_, static_cast<float>(delta.x()), static_cast<float>(delta.y()));
        return;
    }
    const float w = static_cast<float>(std::max(1, width()));
    const float h = static_cast<float>(std::max(1, height()));
    lab_.viewportMouseMoveNorm(static_cast<float>(e->position().x()) / w,
                               static_cast<float>(e->position().y()) / h, w / h);
}

void Viewport::mouseReleaseEvent(QMouseEvent* e) {
    if (e->button() == dragButton_) {
        dragging_ = false;
        dragButton_ = Qt::NoButton;
        if (e->button() == Qt::RightButton) lab_.setRightMouseHeld(false);
    } else if (e->button() == Qt::LeftButton) {
        lab_.viewportLeftRelease();
    }
}

void Viewport::wheelEvent(QWheelEvent* e) {
    lab_.viewportWheel(static_cast<float>(e->angleDelta().y()));
}

int main(int argc, char** argv) {
    qputenv("QT_VULKAN_LIB", QByteArray(SAGE2_VULKAN_LIBRARY));
    sage2::window::ignore_saved_windows();
    QApplication app(argc, argv);
    app.setApplicationName("SAGE·Lab");
    app.setOrganizationName("SAGE2");
    app.setWindowIcon(QIcon(":/icons/sagelab.png"));
    bool test = false, lookdevTest = false, m2Test = false, m3Test = false, m4Test = false, m5Test = false, m6Test = false, m7Test = false, m8Test = false;
    std::filesystem::path captures = "captures/qt";
    std::filesystem::path gltfPath, hdrPath, fontPath;
    QString importBlend,importReport,importBundlePath;
    for (int i = 1; i < argc; ++i) {
        const std::string arg{argv[i]};
        if (arg == "--self-test") test = true;
        else if (arg == "--lookdev-self-test") lookdevTest = true;
        else if (arg == "--m2-self-test") m2Test = true;
        else if (arg == "--m3-self-test") m3Test = true;
        else if (arg == "--m4-self-test") m4Test = true;
        else if (arg == "--m5-self-test") m5Test = true;
        else if (arg == "--m6-self-test") m6Test = true;
        else if (arg == "--m7-self-test") m7Test = true;
        else if (arg == "--m8-self-test") m8Test = true;
        else if (arg == "--capture-dir" && i + 1 < argc) captures = argv[++i];
        else if (arg == "--gltf" && i + 1 < argc) gltfPath = argv[++i];
        else if (arg == "--hdr" && i + 1 < argc) hdrPath = argv[++i];
        else if (arg == "--font" && i + 1 < argc) fontPath = argv[++i];
        else if (arg == "--import-blend" && i+1<argc) importBlend=QString::fromUtf8(argv[++i]);
        else if (arg == "--import-bundle" && i+1<argc) importBundlePath=QString::fromUtf8(argv[++i]);
        else if (arg == "--import-report" && i+1<argc) importReport=QString::fromUtf8(argv[++i]);
    }
    // Tests keep their settings to themselves.
    if (app.arguments().contains("--project-self-test")) {
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, QString::fromStdString((captures / "settings").string()));
    }
    if (!importReport.isEmpty()) {
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,QFileInfo(importReport).absolutePath()+"/settings");
    }
    theme::apply(app);
    try {
        Lab lab(test, lookdevTest, m2Test, m3Test, m4Test, m5Test, m6Test, m7Test, m8Test, captures, gltfPath, hdrPath, fontPath);
        lab.show();
        if (!importBundlePath.isEmpty()) lab.requestBlendImport(importBundlePath,importReport,true);
        else if (!importBlend.isEmpty()) lab.requestBlendImport(importBlend,importReport);
        return app.exec();
    } catch (const std::runtime_error& e) { // see Lab::tick
        std::fprintf(stderr, "SAGE Lab: %s\n", e.what());
        return 1;
    }
}
