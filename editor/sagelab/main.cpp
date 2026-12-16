// SPDX-License-Identifier: MPL-2.0
// SAGE·Lab main window. The editor reaches the engine only through the C11
// engine/graphics ABI; panels see copied editor-side views (model.hpp).
#include "../../runtime/common/window_support.hpp"
#include "panels.hpp"
#include "theme.hpp"
#include "widgets.hpp"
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
    Lab(bool test, bool lookdevTest, std::filesystem::path captures,
        std::filesystem::path gltfPath = {}, std::filesystem::path hdrPath = {})
        : test_{test}, lookdevTest_{lookdevTest}, captures_{std::move(captures)},
          gltfPath_{std::move(gltfPath)}, hdrPath_{std::move(hdrPath)},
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

        session_ = std::make_unique<Session>(&engine_log, this);
        if (!loader_.load()) throw std::runtime_error(loader_.errorString().toStdString());
        auto proc = loader_.resolve("vkGetInstanceProcAddr");
        if (!proc) throw std::runtime_error("Qt host cannot resolve explicit Vulkan loader");
        std::vector<const char*> extensions;
        const auto available = instance_.supportedExtensions();
        // Request only supported WSI extensions; Qt selects its platform surface.
        constexpr std::array candidates{"VK_KHR_surface", "VK_EXT_metal_surface", "VK_MVK_macos_surface",
            "VK_KHR_win32_surface", "VK_KHR_xcb_surface", "VK_KHR_xlib_surface", "VK_KHR_wayland_surface"};
        for (auto name : candidates) if (available.contains(name)) extensions.push_back(name);
        session_->create(reinterpret_cast<std::uint64_t>(proc), extensions, test_ || lookdevTest_);
        instance_.setFlags(QVulkanInstance::NoDebugOutputRedirect);
        instance_.setVkInstance(reinterpret_cast<VkInstance>(session_->info().instance));
        if (!instance_.create()) throw std::runtime_error("Qt cannot adopt engine VkInstance");
        make_viewport();
        const std::string message = "SAGE·Lab connected through C11 ABI · in-memory registry · Reverse-Z";
        session_->check(session_->core.log(session_->engine, SAGE2_LOG_INFO, {message.data(), static_cast<std::uint32_t>(message.size()), 0}), "C11 log");

        restoreLayout();
        fpsClock_.start();
        connect(&timer_, &QTimer::timeout, this, [this] { tick(); });
        timer_.start(16);
    }
    ~Lab() override { shutdown(); }

    void detach() {
        if (attached_) { session_->check(session_->graphics.detach_surface(session_->engine), "Qt detach"); attached_ = false; }
    }

    // Keyboard input that reaches the native viewport window.
    void viewportKey(QKeyEvent* e) {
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
        shelf_ = new SculptShelf;
        sculptTools_ = new SculptTools;

        outlinerDock_ = new PanelDock("Outliner", this);
        outlinerDock_->addPage("Outliner", outliner_);
        rendererDock_ = new PanelDock("Renderer", this);
        rendererDock_->addPage("Render Settings", renderSettings_);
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
        file->addAction(icon(Glyph::Capture), "Capture Viewport", QKeySequence(Qt::Key_F12), this, [this] { captureRequested_ = true; });
        file->addSeparator();
        file->addAction("Close Window", QKeySequence::Close, this, &QWidget::close);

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
        scene->addAction(icon(Glyph::Mesh, theme::mesh), "Import glTF / GLB Mesh...", this, [this] { importGltfDialog(); });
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
        renderSettings_->resetAccumulation = [this] {
            if (attached_) (void)session_->lookdev.reset_accumulation(session_->engine);
        };
        renderSettings_->loadShowcase = [this] { loadShowcaseScene(); };
        renderSettings_->importGltf = [this] { importGltfDialog(); };
        renderSettings_->loadSkybox = [this] { loadSkyboxDialog(); };
        renderSettings_->reloadShaders = [this] { hotReloadShaders(); };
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
        if (!test_ && !lookdevTest_) {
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
        if (test_ || lookdevTest_ || !layoutReady_) return;
        states_[workspace_] = saveState();
        QSettings settings("SAGE2", "SAGE·Lab");
        settings.beginGroup(kSettingsVersion);
        settings.setValue("geometry", saveGeometry());
        settings.setValue("current", workspace_);
        for (auto it = states_.begin(); it != states_.end(); ++it) settings.setValue(QString("workspace%1").arg(it.key()), it.value());
    }

    // ---------------------------------------------------------------- tools
    void setTool(Tool tool) {
        if (tool == Tool::Brush && workspace_ != Sculpt) tool = Tool::Select;
        tool_ = tool;
        for (std::size_t i = 0; i < railButtons_.size(); ++i)
            if (railButtons_[i]) railButtons_[i]->setChecked(i == static_cast<std::size_t>(tool));
        if (!status_) return;
        switch (tool) {
        case Tool::Select: status_->setText("Select · click entities in the Outliner · Esc clears selection"); break;
        case Tool::Move: status_->setText("Move · click the viewport, then arrow keys nudge X/Y (Shift ×5)"); break;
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
        outliner_->select(entity);
        if (auto view = cached(entity)) showEntityInInspector(*view);
        else inspector_->clear();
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
        if (session_->core.entity_destroy(session_->engine, selected_) != SAGE2_OK) return;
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

        entities_.clear();
        for (const auto& item : items) {
            if (!names_.contains(item.entity)) {
                const auto z = item.transform.position.z;
                names_[item.entity] = item.has_renderable && z == .75f ? QString("Near Triangle")
                                    : item.has_renderable && z == .25f ? QString("Far Triangle")
                                    : QString("Entity %1").arg(++created_);
            }
            entities_.push_back({item.entity, names_[item.entity], item.transform, item.has_renderable != 0, item.renderable});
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
        const QStringList labels{"Studio Floor", "Hero Subject", "Chrome Sphere", "Clay Sphere", "Warm Key Light", "Cool Rim Light"};
        for (std::size_t i = 0; i < entities_.size() && i < static_cast<std::size_t>(labels.size()); ++i) {
            names_[entities_[i].id] = labels[static_cast<int>(i)];
            entities_[i].name = labels[static_cast<int>(i)];
        }
        outliner_->setEntities(entities_, selected_);
        if (auto v = cached(selected_)) showEntityInInspector(*v);
        console_->append(SAGE2_LOG_INFO, "Loaded M1 Look-Dev Showcase (Laura-inspired Vulkan 1.3+ Compute Path Tracer).");
    }

    void importGltfDialog() {
        if (!attached_) return;
        const QString path = QFileDialog::getOpenFileName(this, "Import glTF / GLB Mesh", {}, "glTF 2.0 (*.glb *.gltf)");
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
                if (session_->lookdev.settings_get(session_->engine, &rs) == SAGE2_OK && rs.render_mode == SAGE2_RENDER_MODE_PATH_TRACE) {
                    crumb_->setText(QString("<span style='color:#d9dbe1; font-weight:600'>Showcase Scene</span>"
                                            "<span style='color:#62666f'>&nbsp;&nbsp;/&nbsp;&nbsp;Path Trace · %1 spp · %2 ms</span>")
                                        .arg(st.accumulated_frames).arg(st.last_frame_ms, 0, 'f', 1));
                } else {
                    crumb_->setText("<span style='color:#d9dbe1; font-weight:600'>Showcase Scene</span>"
                                    "<span style='color:#62666f'>&nbsp;&nbsp;/&nbsp;&nbsp;Clip-space preview</span>");
                }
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
                    loadShowcaseScene();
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
    bool test_{}, lookdevTest_{}, attached_{}, captureRequested_{}, layoutReady_{}, showcaseBooted_{}, rightMouseHeld_{};
    std::filesystem::path captures_, gltfPath_, hdrPath_;
    QLibrary loader_;
    QVulkanInstance instance_;
    std::unique_ptr<Session> session_;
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
    }
}

void Viewport::mouseMoveEvent(QMouseEvent* e) {
    if (!dragging_) return;
    const QPointF delta = e->position() - lastPos_;
    lastPos_ = e->position();
    lab_.viewportMouseDrag(dragButton_, static_cast<float>(delta.x()), static_cast<float>(delta.y()));
}

void Viewport::mouseReleaseEvent(QMouseEvent* e) {
    if (e->button() == dragButton_) {
        dragging_ = false;
        dragButton_ = Qt::NoButton;
        if (e->button() == Qt::RightButton) lab_.setRightMouseHeld(false);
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
    bool test = false, lookdevTest = false;
    std::filesystem::path captures = "captures/qt";
    std::filesystem::path gltfPath, hdrPath;
    for (int i = 1; i < argc; ++i) {
        const std::string arg{argv[i]};
        if (arg == "--self-test") test = true;
        else if (arg == "--lookdev-self-test") lookdevTest = true;
        else if (arg == "--capture-dir" && i + 1 < argc) captures = argv[++i];
        else if (arg == "--gltf" && i + 1 < argc) gltfPath = argv[++i];
        else if (arg == "--hdr" && i + 1 < argc) hdrPath = argv[++i];
    }
    try {
        Lab lab(test, lookdevTest, captures, gltfPath, hdrPath);
        lab.show();
        return app.exec();
    } catch (const std::exception& e) {
        std::fprintf(stderr, "SAGE Lab: %s\n", e.what());
        return 1;
    }
}
