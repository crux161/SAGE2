// SPDX-License-Identifier: MPL-2.0
// Streamed-world authoring: file and cook, navigation, override brushes and
// settings (WorldPanel), and the live partition map with streaming statistics
// (WorldStreamPanel). Like every panel these only report intent; the window
// owns the engine, and all positions stay doubles in metres.
#pragma once
#include "model.hpp"
#include "widgets.hpp"
#include <sage2/sage2_world_abi.h>
#include <QImage>
#include <QPixmap>
#include <QPolygonF>
#include <QWidget>
#include <functional>
#include <optional>
#include <vector>

class QBoxLayout;
class QCheckBox;
class QComboBox;
class QLineEdit;
class QPushButton;
class QScrollArea;
class QTreeWidget;

namespace lab {
struct WorldStation { const char* name; double x, height, z; float yaw, pitch; };
inline constexpr std::array<WorldStation, SAGE2_BIOME_COUNT> worldStations{{
    {"Coast", 620.0, 5.0, 0.0, 200.0f, -5.0f},
    {"Forest", 3000.0, 2.2, 0.0, 80.0f, 2.0f},
    {"Mountain", 5600.0, 3.0, 0.0, 60.0f, 4.0f},
    {"City", 7500.0, 3.0, 0.0, 105.0f, 6.0f},
    {"Islands", 9300.0, 6.0, 0.0, 85.0f, 12.0f},
}};
inline constexpr double worldStreamBudgetMs = 1.0; // main-thread streaming target per frame

struct WorldOverrideView {
    quint64 key{};
    Sage2WorldOverride desc{};
};
QString worldOverrideTitle(const Sage2WorldOverride& o);
QString grouped(double value, int decimals = 0); // 12 345.6 with thin-space groups

// ----------------------------------------------------------------- WorldMap
// Top-down x/z view (-z up). The node layer is cached; camera motion only
// repaints the markers.
class WorldMap final : public QWidget {
public:
    enum class Click { Teleport, Brush, Focus };
    explicit WorldMap(QWidget* parent = nullptr);
    void begin(std::vector<Sage2WorldNodeInfo> nodes, QPolygonF route); // a world was opened
    void reset();
    void setNodes(std::vector<Sage2WorldNodeInfo> nodes);
    void setCamera(const Sage2WorldPosition& eye, float yawDeg, float fovDeg);
    void setFoci(std::vector<Sage2WorldPosition> foci);
    void setOverrides(std::vector<WorldOverrideView> overrides);
    void setBrush(std::optional<Sage2WorldPosition> target, double radius);
    void setClick(Click click);
    void setFollow(bool on) { follow_ = on; }
    void fit();
    // Samples the terrain backdrop coarse to fine for at most budgetMs.
    void refineBackdrop(double budgetMs);
    bool backdropReady() const { return backdropStep_ == 0; }
    QPointF toWidget(double x, double z) const;
    double paintMs() const { return paintMs_; }
    double zoom() const { return scale_; }
    std::function<void(double, double)> teleport, brush, addFocus;
    std::function<void(int)> removeFocus;
    std::function<bool(double, double, Sage2WorldSurfaceSample&)> sample;
    std::function<void(const QString&)> readout;
protected:
    void paintEvent(QPaintEvent*) override;
    void resizeEvent(QResizeEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void wheelEvent(QWheelEvent*) override;
    void contextMenuEvent(QContextMenuEvent*) override;
    void leaveEvent(QEvent*) override;
private:
    QPointF toWorld(QPointF p) const;
    void clampView();
    void paintLayer();
    void shadeBackdrop();
    void report(QPointF p);
    std::vector<Sage2WorldNodeInfo> nodes_;
    std::vector<Sage2WorldPosition> foci_;
    std::vector<WorldOverrideView> overrides_;
    QPolygonF route_;
    std::optional<Sage2WorldPosition> brushTarget_;
    double brushRadius_{};
    Sage2WorldPosition eye_{};
    float yaw_{}, fov_{60};
    QRectF extent_{-2048, -4096, 14336, 8192}; // replaced by the open world's bounds
    QImage backdrop_;
    std::vector<float> heights_;
    int backdropStep_{}, backdropCursor_{};
    QPixmap layer_;
    bool open_{}, layerDirty_{true}, fitted_{true}, follow_{}, dragging_{}, moved_{}, hovering_{};
    Click click_{Click::Teleport};
    QPointF center_{}, press_{}, last_{}, hover_{};
    double scale_{0.05}, paintMs_{};
};

// Swatches that name every mark on the map; wraps to the width it is given.
class WorldLegend final : public QWidget {
public:
    explicit WorldLegend(QWidget* parent = nullptr);
protected:
    void paintEvent(QPaintEvent*) override;
    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int width) const override { return arrange(width, nullptr); }
    QSize sizeHint() const override { return {158, arrange(158, nullptr)}; }
    QSize minimumSizeHint() const override { return sizeHint(); }
private:
    int arrange(int width, QPainter* painter) const;
};

// Main-thread percentiles against the streaming budget.
class BudgetBars final : public QWidget {
public:
    explicit BudgetBars(QWidget* parent = nullptr);
    void set(float p50, float p95, float p99, double budget);
protected:
    void paintEvent(QPaintEvent*) override;
    QSize sizeHint() const override { return {240, 72}; }
    QSize minimumSizeHint() const override { return {180, 72}; }
private:
    std::array<float, 3> ms_{};
    double budget_{1};
};

// Used / peak / capacity on one track.
class CapacityMeter final : public QWidget {
public:
    explicit CapacityMeter(QWidget* parent = nullptr);
    void set(double used, double peak, double capacity);
protected:
    void paintEvent(QPaintEvent*) override;
    QSize sizeHint() const override { return {240, 14}; }
private:
    double used_{}, peak_{}, capacity_{1};
};

// --------------------------------------------------------- WorldStreamPanel
class WorldStreamPanel final : public QWidget {
public:
    explicit WorldStreamPanel(QWidget* parent = nullptr);
    WorldMap* map() const { return map_; }
    void setStats(const Sage2WorldStats& s);
    void setOpen(bool open);
    void setClick(WorldMap::Click click);
    std::function<void(WorldMap::Click)> clickChanged;
protected:
    void resizeEvent(QResizeEvent*) override;
private:
    QLabel* row(QGridLayout* grid, int line, const QString& name, const QString& tip);
    WorldMap* map_{};
    QBoxLayout* statColumns_{};
    QScrollArea* statScroll_{};
    Segmented* mode_{};
    QLabel* readout_{};
    BudgetBars* budget_{};
    CapacityMeter* pages_{};
    QLabel *pagesText_{}, *peakText_{}, *drawn_{}, *resident_{}, *inflight_{}, *io_{}, *stalls_{}, *fallback_{}, *foci_{}, *read_{}, *foliage_{};
};

// --------------------------------------------------------------- WorldPanel
class WorldPanel final : public QWidget {
public:
    enum class Tone { Idle, Busy, Ok, Error };
    struct Brush { Sage2WorldOverride desc{}; bool groundHeight{}; }; // desc.center is left to the caller
    explicit WorldPanel(QWidget* parent = nullptr);
    void setPath(const QString& path);
    QString path() const;
    void setState(bool open, bool busy, Tone tone, const QString& notice);
    void setSettings(const Sage2WorldSettings& s);
    void setRt(bool on);
    void setPose(const Sage2WorldPosition& eye, const Sage2WorldPosition& origin, const Sage2WorldSurfaceSample& under);
    void setTarget(const std::optional<Sage2WorldPosition>& target, double distance);
    void setOverrides(const std::vector<WorldOverrideView>& overrides);
    void setArmed(bool armed);
    Brush brush() const;
    void setFlySpeed(double metresPerSecond);
    std::function<void(const QString&)> open;
    std::function<void(const QString&, quint64)> cook;
    std::function<void()> close, applyBrush, brushChanged, clearOverrides, resetSettings;
    std::function<void(int)> teleport;
    std::function<void(double, double, double)> goTo;
    std::function<void(double)> flySpeedChanged;
    std::function<void(bool)> stayAboveGround, rtToggled, armed;
    std::function<void(const Sage2WorldSettings&)> settingsChanged;
    std::function<void(quint64)> removeOverride, visitOverride;
private:
    void buildFile(QVBoxLayout* v);
    void buildNavigate(QVBoxLayout* v);
    void buildBrushes(QVBoxLayout* v);
    void buildSettings(QVBoxLayout* v);
    void syncFile();
    void syncBrush();
    void emitSettings();
    // File
    QLineEdit *path_{}, *seed_{};
    QToolButton* browse_{};
    QPushButton *open_{}, *cook_{}, *close_{};
    QLabel* notice_{};
    std::vector<QWidget*> live_; // enabled only while a world is open
    bool isOpen_{}, busy_{}, syncing_{};
    // Navigate
    std::array<QToolButton*, SAGE2_BIOME_COUNT> stations_{};
    Vec3Editor* position_{};
    QLabel *ground_{}, *surface_{}, *origin_{};
    SliderField* flySpeed_{};
    // Brushes
    Segmented* kind_{};
    SliderField *radius_{}, *strength_{};
    std::array<double, SAGE2_WORLD_OVERRIDE_PAINT_BIOME + 1> strengths_{12.0, 0.0, 100.0, 60.0, 100.0};
    QLabel *strengthName_{}, *biomeName_{}, *target_{}, *empty_{};
    QCheckBox* groundHeight_{};
    QComboBox* biome_{};
    QPushButton *apply_{}, *arm_{};
    QTreeWidget* list_{};
    QToolButton* clear_{};
    // Settings
    Sage2WorldSettings settings_{};
    SliderField *detail_{}, *commit_{}, *inflight_{}, *pages_{}, *grace_{};
    SliderField *density_{}, *meshDistance_{}, *farDistance_{}, *grass_{};
    QCheckBox *atmosphere_{}, *shadows_{}, *rt_{};
};
} // namespace lab
