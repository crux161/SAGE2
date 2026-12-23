// SPDX-License-Identifier: MPL-2.0
// SAGE·Lab main window. The editor reaches the engine only through the C11
// engine/graphics ABI; panels see copied editor-side views (model.hpp).
#include "../../runtime/common/window_support.hpp"
#include "../assetdb/asset_db.hpp"
#ifdef SAGE2_WITH_SCRIPTING
#include "../../runtime/player/script_host.hpp"
#endif
#include "panels.hpp"
#include "theme.hpp"
#include "widgets.hpp"
#include "process_plugin.hpp"
#include "scene_import.hpp"
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLineEdit>
#include <QPushButton>
#include <QCheckBox>
#include <QJsonArray>
#include <QJsonDocument>
#include <QFile>
#include <QSaveFile>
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
#include <QMenuBar>
#include <QMessageBox>
#include <QMouseEvent>
#include <QSettings>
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
#include <cmath>
#include <memory>
#include <optional>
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
enum Workspace { Layout = 0, LookDev = 1, Sculpt = 2 };
constexpr const char* kWorkspaceNames[] = {"Layout", "Look-Dev", "Sculpt"};
constexpr const char* kSettingsVersion = "layout/v1";

bool same(const Sage2Transform& a, const Sage2Transform& b) {
    return a.position.x == b.position.x && a.position.y == b.position.y && a.position.z == b.position.z &&
           a.rotation.x == b.rotation.x && a.rotation.y == b.rotation.y && a.rotation.z == b.rotation.z &&
           a.rotation.w == b.rotation.w && a.scale.x == b.scale.x && a.scale.y == b.scale.y && a.scale.z == b.scale.z;
}
} // namespace

class Lab final : public QMainWindow {
public:
    Lab(bool test, bool lookdevTest, bool m2Test, bool m3Test, bool m4Test, bool m5Test, bool m6Test, bool m7Test, std::filesystem::path captures,
        std::filesystem::path gltfPath = {}, std::filesystem::path hdrPath = {}, std::filesystem::path fontPath = {})
        : test_{test}, lookdevTest_{lookdevTest}, m2Test_{m2Test}, m3Test_{m3Test}, m4Test_{m4Test}, m5Test_{m5Test}, m6Test_{m6Test}, m7Test_{m7Test}, captures_{std::move(captures)},
          gltfPath_{std::move(gltfPath)}, hdrPath_{std::move(hdrPath)}, fontPath_{std::move(fontPath)},
          loader_{QStringLiteral(SAGE2_VULKAN_LIBRARY)} {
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
        session_->create(reinterpret_cast<std::uint64_t>(proc), extensions, test_ || lookdevTest_ || m2Test_ || m3Test_ || m4Test_ || m5Test_ || m6Test_ || m7Test_ || QCoreApplication::arguments().contains("--import-report"));
        instance_.setFlags(QVulkanInstance::NoDebugOutputRedirect);
        instance_.setVkInstance(reinterpret_cast<VkInstance>(session_->info().instance));
        if (!instance_.create()) throw std::runtime_error("Qt cannot adopt engine VkInstance");
        make_viewport();
        const std::string message = "SAGE·Lab connected through C11 ABI · SQLite editor AssetDB · Jolt + C# M2";
        session_->check(session_->core.log(session_->engine, SAGE2_LOG_INFO, {message.data(), static_cast<std::uint32_t>(message.size()), 0}), "C11 log");
        initAssetDatabase();

        restoreLayout();
        fpsClock_.start();
        connect(&timer_, &QTimer::timeout, this, [this] { tick(); });
        timer_.start(16);
    }
    ~Lab() override { shutdown(); }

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
            moveCameraKey(e->key());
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

    void viewportMouseDrag(Qt::MouseButton btn, float dx, float dy) {
        if (!attached_) return;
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

    void setRightMouseHeld(bool held) noexcept { rightMouseHeld_ = held; }

    void viewportLeftPress(float nx, float ny, float aspect) {
        if (!attached_ || playing_) return;
        Sage2PickResult hit{};
        if (session_->viewport.pick_ray(session_->engine, nx, ny, aspect, &hit) != SAGE2_OK) return;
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
                Sage2Transform next{};
                if (session_->viewport.gizmo_drag(session_->engine, selected_, gmode, activeAxis_,
                                                  gizmoPrevNx_, gizmoPrevNy_, nx, ny, aspect, &next) == SAGE2_OK) {
                    gizmoPrevNx_ = nx;
                    gizmoPrevNy_ = ny;
                    editTransform(selected_, next);
                }
            }
            return;
        }
        if (selected_ && currentGizmoMode() != SAGE2_GIZMO_MODE_NONE) {
            Sage2PickResult hit{};
            if (session_->viewport.pick_ray(session_->engine, nx, ny, aspect, &hit) == SAGE2_OK &&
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
        TransformCommand(Lab& lab, Sage2Entity entity, Sage2Transform before, Sage2Transform after, const QString& text)
            : QUndoCommand(text), lab_{lab}, entity_{entity}, before_{before}, after_{after} {}
        void undo() override { lab_.applyTransform(entity_, before_); }
        void redo() override { if (applied_) lab_.applyTransform(entity_, after_); applied_ = true; }
    private:
        Lab& lab_;
        Sage2Entity entity_;
        Sage2Transform before_, after_;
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
        docks_ = {outlinerDock_, rendererDock_, inspectorDock_, libraryDock_, browserDock_, sculptDock_, shelfDock_};
        for (auto d : docks_) d->setMinimumWidth(220);
        browserDock_->setMinimumWidth(320);
        inspectorDock_->setMinimumWidth(300);
        sculptDock_->setMinimumWidth(270);
        shelfDock_->setMinimumWidth(320);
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
        logo->setPixmap(pixmap(Glyph::LookDev, theme::accentHi, 18, devicePixelRatioF()));
        logo->setContentsMargins(2, 0, 4, 0);
        bar->addWidget(logo);
        auto brand = new QLabel("SAGE·LAB");
        brand->setObjectName("brand");
        bar->addWidget(brand);
        auto project = new QLabel("Showcase");
        project->setObjectName("brandSub");
        bar->addWidget(project);
        auto spacerL = new QWidget;
        spacerL->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
        bar->addWidget(spacerL);
        workspaces_ = new Segmented;
        workspaces_->add("Layout", Glyph::Layout, "Scene layout workspace (Ctrl+1)");
        workspaces_->add("Look-Dev", Glyph::LookDev, "Materials and rendering workspace (Ctrl+2)");
        workspaces_->add("Sculpt", Glyph::Sculpt, "Asset sculpting workspace (Ctrl+3)");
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
        file->addAction(icon(Glyph::Folder), "Open Scene (.sage2scene)...", QKeySequence::Open, this, [this] { openSceneDialog(); });
        file->addAction(icon(Glyph::Folder), "Save Scene (.sage2scene)...", QKeySequence::Save, this, [this] { saveSceneDialog(); });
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

        auto scene = menuBar()->addMenu("&Scene");
        scene->addAction(icon(Glyph::LookDev, theme::accentHi), "Load M1 Look-Dev Showcase", this, [this] { loadShowcaseScene(); });
        scene->addAction(icon(Glyph::Material, theme::accentHi), "Load Glass Dragon Showcase (OBJ)", this, [this] { loadGlassDragonShowcase(); });
        scene->addAction(icon(Glyph::Mesh, theme::mesh), "Import Mesh (glTF / GLB / OBJ)...", this, [this] { importGltfDialog(); });
        scene->addAction(icon(Glyph::Texture, theme::texture), "Load HDR Skybox...", this, [this] { loadSkyboxDialog(); });
        scene->addSeparator();
        scene->addAction(icon(Glyph::Entity), "Add Empty Entity", QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_N), this, [this] { addEntity(false); });
        scene->addAction(icon(Glyph::Mesh, theme::mesh), "Add Triangle Renderable", this, [this] { addEntity(true); });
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
        auto panels = view->addMenu("Panels");
        for (auto d : docks_) panels->addAction(d->toggleViewAction());

        auto window = menuBar()->addMenu("&Window");
        for (int i = 0; i < 3; ++i)
            window->addAction(icon(i == 0 ? Glyph::Layout : i == 1 ? Glyph::LookDev : Glyph::Sculpt), QString("%1 Workspace").arg(kWorkspaceNames[i]),
                              QKeySequence(Qt::CTRL | static_cast<Qt::Key>(Qt::Key_1 + i)), this, [this, i] { workspaces_->setCurrent(i); switchWorkspace(i); });
        window->addSeparator();
        window->addAction(icon(Glyph::Reset), "Reset Current Workspace", this, [this] { applyDefaultLayout(workspace_); });

        auto help = menuBar()->addMenu("&Help");
        help->addAction(icon(Glyph::Info), "About SAGE·Lab", this, [this] {
            QMessageBox::about(this, "About SAGE·Lab",
                "<b>SAGE·Lab</b><br>SAGE2 editor · Qt Widgets (LGPLv3, dynamically linked) · MPL-2.0<br><br>"
                "Talks to the engine only through the C11 ABI.");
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
        inspector_->transformEdited = [this](Sage2Entity e, Sage2Transform t) { editTransform(e, t); };
        inspector_->transformCommitted = [this] { commitEdit(); };
        inspector_->transformReset = [this](Sage2Entity e, Sage2Transform t) {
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

    // ---------------------------------------------------------- workspaces
    void applyDefaultLayout(int ws) {
        for (auto d : docks_) { removeDockWidget(d); d->setFloating(false); }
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

    void restoreLayout() {
        int ws = (test_ ? Layout : LookDev);
        if (!test_ && !lookdevTest_ && !m4Test_) {
            QSettings settings("SAGE2", "SAGE·Lab");
            settings.beginGroup(kSettingsVersion);
            restoreGeometry(settings.value("geometry").toByteArray());
            for (int i = 0; i < 3; ++i)
                if (auto s = settings.value(QString("workspace%1").arg(i)).toByteArray(); !s.isEmpty()) states_[i] = s;
            ws = std::clamp(settings.value("current", static_cast<int>(LookDev)).toInt(), 0, 2);
        }
        workspaces_->setCurrent(ws);
        switchWorkspace(ws);
    }

    void saveLayout() {
        if (test_ || lookdevTest_ || m4Test_ || !layoutReady_) return;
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
        candidates.push_back(std::filesystem::path{SAGE2_SOURCE_DIR} / "reference/Text-Rendering/Assets/Fonts/OpenSans/OpenSans-Regular.ttf");
        candidates.push_back(std::filesystem::path{SAGE2_SOURCE_DIR} / "reference/Text-Rendering/Assets/Fonts/JetBrains-Mono/JetBrainsMonoNL-Regular.ttf");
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
            const float step = coarse ? 0.25f : 0.05f;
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
    void applyTransform(Sage2Entity entity, const Sage2Transform& t) {
        if (session_->core.transform_set(session_->engine, entity, &t) != SAGE2_OK) {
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

    void editTransform(Sage2Entity entity, const Sage2Transform& t) {
        auto view = cached(entity);
        if (!view) return;
        if (!edit_.active || edit_.entity != entity) {
            commitEdit();
            edit_ = {entity, view->transform, true};
        }
        if (session_->core.transform_set(session_->engine, entity, &t) == SAGE2_OK) view->transform = t;
    }

    void commitEdit() {
        if (!edit_.active) return;
        edit_.active = false;
        auto view = cached(edit_.entity);
        if (view && !same(view->transform, edit_.before))
            undo_.push(new TransformCommand(*this, edit_.entity, edit_.before, view->transform, "Edit transform"));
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
            Sage2Transform t{};
            session_->core.transform_get(session_->engine, entity, &t);
            t.position = {-0.55f + 0.2f * static_cast<float>(created_ % 6), 0.45f, 0.5f};
            t.scale = {0.35f, 0.35f, 1.0f};
            session_->core.transform_set(session_->engine, entity, &t);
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
        t.position.x += 0.1f;
        t.position.y -= 0.1f;
        session_->core.transform_set(session_->engine, entity, &t);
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
            EntityView view{item.entity, names_[item.entity], item.transform, item.has_renderable != 0, item.renderable,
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
                    (void)session_->core.transform_set(session_->engine, e.id, &xf);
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

    // --------------------------------------------------------- M2 Asset DB & Scene Save/Load
    void initAssetDatabase() {
        const std::filesystem::path dbPath = (m2Test_ || QCoreApplication::arguments().contains("--import-report"))
            ? (captures_ / "sage2_assets.db")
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
        std::filesystem::create_directories(path.parent_path());
        std::ostringstream out;
        if (!out) return false;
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
        if (!(in >> magic >> ver) || magic != "SAGE2SCENE" || (ver != 1 && ver != 2)) return false;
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
                Sage2Transform t{};
                if (in >> id >> t.position.x >> t.position.y >> t.position.z
                       >> t.rotation.x >> t.rotation.y >> t.rotation.z >> t.rotation.w
                       >> t.scale.x >> t.scale.y >> t.scale.z) {
                    (void)session_->core.transform_set(session_->engine, id, &t);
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
        }
        snapshots();
        refreshScriptInspector();
        return true;
    }

    void saveSceneDialog() {
        const QString out = QFileDialog::getSaveFileName(this, "Save SAGE2 Scene", "showcase.sage2scene", "SAGE2 Scene (*.sage2scene)");
        if (!out.isEmpty() && saveSceneTo(std::filesystem::path{out.toStdString()}))
            console_->append(SAGE2_LOG_INFO, QString("Saved scene to %1").arg(out));
    }

    void openSceneDialog() {
        const QString in = QFileDialog::getOpenFileName(this, "Open SAGE2 Scene", {}, "SAGE2 Scene (*.sage2scene)");
        if (!in.isEmpty() && openSceneFrom(std::filesystem::path{in.toStdString()}))
            console_->append(SAGE2_LOG_INFO, QString("Loaded scene from %1").arg(in));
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
        if (hudFont_ != SAGE2_INVALID_FONT) {
            (void)session_->overlay.destroy_font(session_->engine, hudFont_);
            hudFont_ = SAGE2_INVALID_FONT;
        }
        else startPlayMode(1);
    }

    void startPlayMode(int revision) {
#ifdef SAGE2_WITH_SCRIPTING
        if (!attached_ || playing_) return;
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
            (void)session_->core.transform_set(session_->engine, id, &xf);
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
        const auto guid=QRandomGenerator::global()->generate64() & UINT64_C(0x7FFFFFFFFFFFFFFF);
        if (!importBundle(session_->scene,session_->engine,staging,guid ? guid : 1,bundle,hydrationError)) {
            const auto diagnostic=QString::fromUtf8(session_->info().diagnostic);
            if (!job.isEmpty()) QDir(job).removeRecursively();
            importFailure(hydrationError+"\n"+diagnostic); return;
        }
        for (auto it=bundle.names.cbegin();it!=bundle.names.cend();++it) names_[it.key()]=it.value();
        imports_.insert(bundle.root,staging);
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
        device_->setText(QString("%1  ·  Vulkan %2.%3").arg(QString::fromUtf8(info.device_name)).arg(info.api_version >> 22).arg((info.api_version >> 12) & 1023));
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
                    crumb_->setText(QString("<span style='color:#d9dbe1; font-weight:600'>Showcase Scene</span>"
                                            "<span style='color:#62666f'>&nbsp;&nbsp;/&nbsp;&nbsp;Path Trace · %1 spp · %2 ms</span>")
                                        .arg(st.accumulated_frames).arg(st.last_frame_ms, 0, 'f', 1));
                } else {
                    crumb_->setText("<span style='color:#d9dbe1; font-weight:600'>Showcase Scene</span>"
                                    "<span style='color:#62666f'>&nbsp;&nbsp;/&nbsp;&nbsp;Clip-space preview</span>");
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
    }

    void tick() {
        try {
            ++ticks_;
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
            if (!viewport_->isExposed()) {
                if (attached_) {
                    Sage2GraphicsFrame frame{};
                    session_->check(session_->graphics.draw(session_->engine, 0, 0, 0, &frame), "Qt hidden suspension");
                    ++suspended_;
                }
                if (test_ && ticks_ > 400) throw std::runtime_error("Qt window failed to expose");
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
                    Sage2Transform before{}, dragged{}, afterUndo{};
                    session_->check(session_->core.transform_get(session_->engine, selected_, &before), "M3 before drag");
                    session_->check(session_->viewport.gizmo_drag(session_->engine, selected_,
                        SAGE2_GIZMO_MODE_TRANSLATE, SAGE2_GIZMO_AXIS_X, 0.50f, 0.50f, 0.62f, 0.50f, aspect, &dragged), "M3 gizmo drag");
                    if (dragged.position.x <= before.position.x + 0.15f)
                        throw std::runtime_error("M3 gizmo X-axis drag did not translate entity +X");
                    editTransform(selected_, dragged);
                    commitEdit();
                    undo_.undo();
                    session_->check(session_->core.transform_get(session_->engine, selected_, &afterUndo), "M3 after undo");
                    if (std::abs(afterUndo.position.x - before.position.x) > 1e-4f)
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
                constexpr float dt = 1.0f / 60.0f;
                (void)session_->core.advance_time(session_->engine, dt);
                (void)scriptHost_->game().update(&session_->gameplay, dt);
                (void)scriptHost_->game().fixed_update(&session_->gameplay, dt);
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
            Sage2GraphicsFrame frame{};
            instance_.presentAboutToBeQueued(viewport_);
            const auto status = session_->graphics.draw(session_->engine, suspend ? 0 : static_cast<std::uint32_t>(size.width()),
                suspend ? 0 : static_cast<std::uint32_t>(size.height()), capture ? 1 : 0, &frame);
            instance_.presentQueued(viewport_);
            if (status == SAGE2_GRAPHICS_SURFACE_LOST) { replace_viewport(); return; }
            session_->check(status, "Qt draw");
            if (lookdevTest_ && !frame.skipped) {
                Sage2LookDevStats st{};
                if (session_->lookdev.stats_get(session_->engine, &st) == SAGE2_OK) lookdevFrameMs_.push_back(st.last_frame_ms);
            }
            if (frame.skipped) ++suspended_;
            else updateStats(frame, size);
            if (capture && frame.captured_bytes) {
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
        } catch (const std::exception& e) {
            std::fprintf(stderr, "SAGE Lab: %s\n", e.what());
            timer_.stop();
            shutdown();
            QApplication::exit(1);
        }
    }

    void shutdown() noexcept {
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
        commitEdit();
        saveLayout();
        shutdown();
        QMainWindow::closeEvent(e);
    }

    // State.
    bool test_{}, lookdevTest_{}, m2Test_{}, m3Test_{}, m4Test_{}, m5Test_{}, m6Test_{}, m7Test_{}, attached_{}, captureRequested_{}, layoutReady_{}, showcaseBooted_{}, rightMouseHeld_{};
    bool playing_{}, hudEnabled_{};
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
    std::vector<std::pair<Sage2Entity, Sage2Transform>> prePlaySnapshot_;
    QLibrary loader_;
    QVulkanInstance instance_;
    std::unique_ptr<Session> session_;
    ProcessPlugin importer_;
    QHash<Sage2Entity,QString> imports_;
    QString importReport_;
    Viewport* viewport_{};
    QWidget* container_{};
    QVBoxLayout* frameLayout_{};
    QTimer timer_;
    unsigned ticks_{}, suspended_{};
    int created_{}, importedGltf_{};
    QElapsedTimer fpsClock_;
    int fpsFrames_{};
    double fps_{};

    Sage2Entity selected_{};
    Sage2AssetGuid selectedAsset_{};
    std::vector<EntityView> entities_;
    std::vector<AssetView> assets_;
    std::vector<float> lookdevFrameMs_;
    QHash<Sage2Entity, QString> names_;
    QUndoStack undo_;
    struct { Sage2Entity entity{}; Sage2Transform before{}; bool active{}; } edit_;
    Tool tool_{Tool::Select};
    int workspace_{Layout};
    QHash<int, QByteArray> states_;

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
    PanelDock *outlinerDock_{}, *rendererDock_{}, *inspectorDock_{}, *libraryDock_{}, *browserDock_{}, *sculptDock_{}, *shelfDock_{};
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
    QApplication app(argc, argv);
    theme::apply(app);
    app.setApplicationName("SAGE·Lab");
    app.setOrganizationName("SAGE2");
    bool test = false, lookdevTest = false, m2Test = false, m3Test = false, m4Test = false, m5Test = false, m6Test = false, m7Test = false;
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
        else if (arg == "--capture-dir" && i + 1 < argc) captures = argv[++i];
        else if (arg == "--gltf" && i + 1 < argc) gltfPath = argv[++i];
        else if (arg == "--hdr" && i + 1 < argc) hdrPath = argv[++i];
        else if (arg == "--font" && i + 1 < argc) fontPath = argv[++i];
        else if (arg == "--import-blend" && i+1<argc) importBlend=QString::fromUtf8(argv[++i]);
        else if (arg == "--import-bundle" && i+1<argc) importBundlePath=QString::fromUtf8(argv[++i]);
        else if (arg == "--import-report" && i+1<argc) importReport=QString::fromUtf8(argv[++i]);
    }
    if (!importReport.isEmpty()) {
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,QFileInfo(importReport).absolutePath()+"/settings");
    }
    try {
        Lab lab(test, lookdevTest, m2Test, m3Test, m4Test, m5Test, m6Test, m7Test, captures, gltfPath, hdrPath, fontPath);
        lab.show();
        if (!importBundlePath.isEmpty()) lab.requestBlendImport(importBundlePath,importReport,true);
        else if (!importBlend.isEmpty()) lab.requestBlendImport(importBlend,importReport);
        return app.exec();
    } catch (const std::exception& e) {
        std::fprintf(stderr, "SAGE Lab: %s\n", e.what());
        return 1;
    }
}
