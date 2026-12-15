// SPDX-License-Identifier: MPL-2.0
#include "../../runtime/common/window_support.hpp"
#include "theme.hpp"
#include <QApplication>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QLabel>
#include <QToolBar>
#include <QVBoxLayout>
#include <QCloseEvent>
#include <QDockWidget>
#include <QHeaderView>
#include <QLibrary>
#include <QMainWindow>
#include <QMenuBar>
#include <QStatusBar>
#include <QTableWidget>
#include <QTextEdit>
#include <QTimer>
#include <QTreeWidget>
#include <QVulkanInstance>
#include <QWindow>
#include <array>
#include <memory>
using sage2::window::Session;
class Lab;
class Viewport final : public QWindow {
public:
    explicit Viewport(Lab& lab) : lab_{lab} { setSurfaceType(QSurface::VulkanSurface); }
protected:
    bool event(QEvent*) override;
private:
    Lab& lab_;
};
class Lab final : public QMainWindow {
public:
    Lab(bool test, std::filesystem::path captures) : test_{test}, captures_{std::move(captures)}, loader_{QStringLiteral(SAGE2_VULKAN_LIBRARY)} {
        setWindowTitle(QStringLiteral("SAGE·Lab — Vulkan workspace")); resize(1440,900);
        setDockOptions(AllowNestedDocks|AllowTabbedDocks|AnimatedDocks);
        scene_=new QTreeWidget; scene_->setHeaderLabels({"Scene Hierarchy","Depth"});
        scene_->setMinimumWidth(225); scene_->setRootIsDecorated(false);
        scene_->setColumnWidth(0,165); scene_->setAlternatingRowColors(true);
        assets_=new QTableWidget; assets_->setColumnCount(4); assets_->setHorizontalHeaderLabels({"GUID","Type","Handle","Bytes"});
        assets_->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
        assets_->verticalHeader()->setDefaultSectionSize(26); assets_->verticalHeader()->hide();
        assets_->setAlternatingRowColors(true); assets_->setShowGrid(false);
        assets_->setSelectionBehavior(QAbstractItemView::SelectRows);
        assets_->setEditTriggers(QAbstractItemView::NoEditTriggers); assets_->setMinimumHeight(170);
        log_=new QTextEdit; log_->setReadOnly(true); log_->setMinimumHeight(110);
        auto dock=[&](const QString& title,QWidget* widget,Qt::DockWidgetArea area) {
            auto d=new QDockWidget(title,this);d->setObjectName(title);d->setWidget(widget);addDockWidget(area,d);return d;
        };
        auto sceneDock=dock("Scene Hierarchy",scene_,Qt::LeftDockWidgetArea);
        auto assetDock=dock("Asset Registry",assets_,Qt::BottomDockWidgetArea);
        auto logDock=dock("Log",log_,Qt::BottomDockWidgetArea);
        tabifyDockWidget(assetDock,logDock); assetDock->raise();
        auto properties=new QWidget;properties->setMinimumWidth(240);properties->setMaximumWidth(390);
        auto form=new QFormLayout(properties);form->setContentsMargins(12,10,12,12);
        selectedLabel_=new QLabel("Select an entity");selectedLabel_->setWordWrap(true);form->addRow(selectedLabel_);
        auto section=new QLabel("TRANSFORM / POSITION");section->setObjectName("section");form->addRow(section);
        for (int axis=0;axis<3;++axis) {
            position_[axis]=new QDoubleSpinBox;position_[axis]->setRange(-10000,10000);position_[axis]->setDecimals(3);position_[axis]->setSingleStep(.05);
            form->addRow(QStringList{"X","Y","Z"}[axis],position_[axis]);
            connect(position_[axis],&QDoubleSpinBox::valueChanged,this,[this] {edit_transform();});
        }
        renderableLabel_=new QLabel;renderableLabel_->setWordWrap(true);form->addRow(renderableLabel_);
        auto propertyDock=dock("Properties",properties,Qt::RightDockWidgetArea);
        resizeDocks({sceneDock,propertyDock},{225,250},Qt::Horizontal);
        connect(scene_,&QTreeWidget::itemSelectionChanged,this,[this] { selection(); });
        auto view=menuBar()->addMenu("View");
        for (auto d : {sceneDock,assetDock,logDock,propertyDock}) view->addAction(d->toggleViewAction());
        auto file=menuBar()->addMenu("File");file->addAction("Close",QKeySequence::Close,this,&QWidget::close);
        auto toolbar=addToolBar("Workspace");toolbar->setMovable(false);toolbar->setIconSize({16,16});
        auto brand=new QLabel("SAGE·LAB");brand->setObjectName("brand");toolbar->addWidget(brand);toolbar->addSeparator();
        toolbar->addAction("Refresh scene",this,[this] {if (attached_) snapshots();});
        toolbar->addAction("Capture viewport",this,[this] {captureRequested_=true;});
        auto hint=new QLabel("   Scene / Vulkan");toolbar->addWidget(hint);
        session_=std::make_unique<Session>(&engine_log,this);
        if (!loader_.load()) throw std::runtime_error(loader_.errorString().toStdString());
        auto proc=loader_.resolve("vkGetInstanceProcAddr");
        if (!proc) throw std::runtime_error("Qt host cannot resolve explicit Vulkan loader");
        std::vector<const char*> extensions;
        const auto available=instance_.supportedExtensions();
        // Request only supported WSI extensions; Qt selects its platform surface.
        constexpr std::array candidates{"VK_KHR_surface","VK_EXT_metal_surface","VK_MVK_macos_surface",
            "VK_KHR_win32_surface","VK_KHR_xcb_surface","VK_KHR_xlib_surface","VK_KHR_wayland_surface"};
        for (auto name:candidates) if (available.contains(name)) extensions.push_back(name);
        session_->create(reinterpret_cast<std::uint64_t>(proc),extensions,test_);
        instance_.setFlags(QVulkanInstance::NoDebugOutputRedirect);
        instance_.setVkInstance(reinterpret_cast<VkInstance>(session_->info().instance));
        if (!instance_.create()) throw std::runtime_error("Qt cannot adopt engine VkInstance");
        make_viewport();
        const std::string message="SAGE·Lab connected through C11 ABI · in-memory registry · Reverse-Z";
        session_->check(session_->core.log(session_->engine,SAGE2_LOG_INFO,{message.data(),static_cast<std::uint32_t>(message.size()),0}),"C11 log");
        connect(&timer_,&QTimer::timeout,this,[this]{ tick(); });timer_.start(16);
    }
    ~Lab() override { shutdown(); }
    void detach() {
        if (attached_) { session_->check(session_->graphics.detach_surface(session_->engine),"Qt detach");attached_=false; }
    }
private:
    static void SAGE2_CDECL engine_log(void* user,Sage2LogLevel level,Sage2StringView text) noexcept {
        auto& lab=*static_cast<Lab*>(user);
        lab.log_->append(QString("[%1] %2").arg(level).arg(QString::fromUtf8(text.data,static_cast<qsizetype>(text.len))));
        Session::log(nullptr,level,text);
    }
    void make_viewport() {
        viewport_=new Viewport(*this);viewport_->setVulkanInstance(&instance_);
        auto container=QWidget::createWindowContainer(viewport_,this);container->setMinimumSize(360,280);
        container->setFocusPolicy(Qt::StrongFocus);setCentralWidget(container);
    }
    void snapshots() {
        auto& s=*session_;std::uint32_t count{};
        s.check(s.graphics.scene_items(s.engine,nullptr,0,&count),"Qt scene count");
        std::vector<Sage2SceneItem> items(count);s.check(s.graphics.scene_items(s.engine,items.data(),count,&count),"Qt scene snapshot");
        const auto previous=selected_;scene_->clear();
        for (const auto& item:items) {
            const auto name=item.transform.position.z==.75f?QString("Near triangle"):item.transform.position.z==.25f?QString("Far triangle"):QString("Entity %1").arg(item.entity);
            auto node=new QTreeWidgetItem(scene_,{name,QString::number(item.transform.position.z)});
            node->setData(0,Qt::UserRole,QVariant::fromValue<qulonglong>(item.entity));
            if (item.entity==previous) scene_->setCurrentItem(node);
            node->setToolTip(0,QString("Transform (%1, %2, %3), Renderable %4").arg(item.transform.position.x).arg(item.transform.position.y).arg(item.transform.position.z).arg(item.has_renderable));
        }
        s.check(s.graphics.asset_items(s.engine,nullptr,0,&count),"Qt asset count");
        std::vector<Sage2AssetInfo> records(count);s.check(s.graphics.asset_items(s.engine,records.data(),count,&count),"Qt asset snapshot");
        if (!scene_->currentItem() && scene_->topLevelItemCount()) scene_->setCurrentItem(scene_->topLevelItem(0));
        assets_->setRowCount(static_cast<int>(count));int row=0;
        constexpr std::array type{"Invalid","Mesh","Texture","Material","Shader"};
        for (const auto& record:records) {
            const QStringList fields{QString::number(record.guid,16),type[std::min(record.type,4u)],QString::number(record.handle,16),QString::number(record.data.byte_size)};
            for (int col=0;col<4;++col) assets_->setItem(row,col,new QTableWidgetItem(fields[col]));
            ++row;
        }
    }
    void selection() {
        if (!session_ || !scene_->currentItem()) return;
        selected_=scene_->currentItem()->data(0,Qt::UserRole).toULongLong();
        Sage2Transform transform{};session_->check(session_->core.transform_get(session_->engine,selected_,&transform),"selected transform");
        syncing_=true;
        const float values[]{transform.position.x,transform.position.y,transform.position.z};
        for(int i=0;i<3;++i) position_[i]->setValue(values[i]);
        syncing_=false;selectedLabel_->setText(QString("Entity %1").arg(selected_));
        Sage2Renderable renderable{};
        const auto result=session_->core.renderable_get(session_->engine,selected_,&renderable);
        renderableLabel_->setText(result==SAGE2_OK?QString("Renderable\nMesh  %1\nMaterial  %2").arg(renderable.mesh,0,16).arg(renderable.material,0,16):QString("No renderable"));
    }
    void edit_transform() {
        if (syncing_ || !selected_ || !session_) return;
        Sage2Transform transform{};
        session_->check(session_->core.transform_get(session_->engine,selected_,&transform),"edit transform read");
        transform.position={static_cast<float>(position_[0]->value()),static_cast<float>(position_[1]->value()),static_cast<float>(position_[2]->value())};
        session_->check(session_->core.transform_set(session_->engine,selected_,&transform),"edit transform write");
    }
    void tick() {
        try {
            ++ticks_;
            if (test_ && ticks_==15) {
                position_[0]->setValue(.125);
                Sage2Transform actual{};session_->check(session_->core.transform_get(session_->engine,selected_,&actual),"property editor roundtrip");
                if (actual.position.x!=.125f) throw std::runtime_error("Properties control did not update C11 transform");
                position_[0]->setValue(0);snapshots();
            }
            if (test_ && ticks_==35) resize(1560,980);
            if (test_ && ticks_==60) showMinimized();
            if (test_ && ticks_==67) showNormal();
            if (test_ && ticks_==90) {
                detach();delete takeCentralWidget();viewport_=nullptr;make_viewport();
            }
            if (!viewport_->isExposed()) {
                if (attached_) { Sage2GraphicsFrame frame{};session_->check(session_->graphics.draw(session_->engine,0,0,0,&frame),"Qt hidden suspension");++suspended_; }
                if (test_ && ticks_>400) throw std::runtime_error("Qt window failed to expose");
                return;
            }
            if (!attached_) {
                const auto surface=QVulkanInstance::surfaceForWindow(viewport_);
                if (!surface) throw std::runtime_error("Qt returned no Vulkan surface");
                session_->check(session_->graphics.attach_surface(session_->engine,reinterpret_cast<std::uint64_t>(surface)),"Qt attach");attached_=true;snapshots();
            }
            const bool suspend=isMinimized() || (test_ && ticks_>=60 && ticks_<67);
            auto size=viewport_->size()*viewport_->devicePixelRatio();
            const bool capture=captureRequested_ || (test_ && (ticks_==25 || ticks_==50 || ticks_==110));
            Sage2GraphicsFrame frame{};
            instance_.presentAboutToBeQueued(viewport_);
            const auto status=session_->graphics.draw(session_->engine,suspend?0:static_cast<std::uint32_t>(size.width()),suspend?0:static_cast<std::uint32_t>(size.height()),capture?1:0,&frame);
            instance_.presentQueued(viewport_);
            if (status==SAGE2_GRAPHICS_SURFACE_LOST) {
                detach();delete takeCentralWidget();viewport_=nullptr;make_viewport();return;
            }
            session_->check(status,"Qt draw");
            if (frame.skipped) ++suspended_;
            if (capture && frame.captured_bytes) {session_->capture(captures_/(std::to_string(ticks_)+".ppm"),frame);captureRequested_=false;}
            if (ticks_%30==0) {
                auto info=session_->info();statusBar()->showMessage(QString("%1  |  Vulkan %2.%3  |  %4 frames  |  validation %5 errors / %6 warnings")
                    .arg(QString::fromUtf8(info.device_name)).arg(info.api_version>>22).arg((info.api_version>>12)&1023)
                    .arg(info.frames).arg(info.validation_errors).arg(info.validation_warnings));
            }
            if (test_ && ticks_>=120) {
                session_->finish(captures_,suspended_);
                if (scene_->topLevelItemCount()!=2 || assets_->rowCount()!=5 || log_->toPlainText().isEmpty()) throw std::runtime_error("Qt docks did not query C11 data");
                timer_.stop(); close();
            }
        } catch (const std::exception& e) {
            std::fprintf(stderr,"SAGE Lab: %s\n",e.what());timer_.stop();shutdown();QApplication::exit(1);
        }
    }
    void shutdown() noexcept {
        if (!session_) return;
        timer_.stop();
        if (attached_) { (void)session_->graphics.detach_surface(session_->engine); attached_=false; }
        // Qt destroys its surface before the adopted engine instance is released.
        delete takeCentralWidget();viewport_=nullptr;
        instance_.destroy();
        (void)session_->graphics.destroy(session_->engine);session_.reset();
        std::puts("PASS Qt shared Widgets shell, C11 docks and orderly surface/device teardown");
    }
    void closeEvent(QCloseEvent* e) override { shutdown(); QMainWindow::closeEvent(e); }
    bool test_{},attached_{},syncing_{},captureRequested_{};Sage2Entity selected_{};
    std::array<QDoubleSpinBox*,3> position_{};QLabel* selectedLabel_{};QLabel* renderableLabel_{};
    unsigned ticks_{},suspended_{};
    std::filesystem::path captures_;QLibrary loader_;QVulkanInstance instance_;
    std::unique_ptr<Session> session_;Viewport* viewport_{};QTreeWidget* scene_{};QTableWidget* assets_{};QTextEdit* log_{};QTimer timer_;
};
bool Viewport::event(QEvent* event) {
    if (event->type()==QEvent::PlatformSurface && static_cast<QPlatformSurfaceEvent*>(event)->surfaceEventType()==QPlatformSurfaceEvent::SurfaceAboutToBeDestroyed) lab_.detach();
    return QWindow::event(event);
}
int main(int argc,char** argv) {
    qputenv("QT_VULKAN_LIB",QByteArray(SAGE2_VULKAN_LIBRARY));
    QApplication app(argc,argv);apply_workspace_theme(app);app.setApplicationName("SAGE·Lab");
    bool test=false;std::filesystem::path captures="captures/qt";
    for(int i=1;i<argc;++i) {
        if (std::string(argv[i])=="--self-test") test=true;
        else if(std::string(argv[i])=="--capture-dir" && i+1<argc) captures=argv[++i];
    }
    try { Lab lab(test,captures);lab.show();return app.exec(); }
    catch(const std::exception& e) {std::fprintf(stderr,"SAGE Lab: %s\n",e.what());return 1;}
}
