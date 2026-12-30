// SPDX-License-Identifier: MPL-2.0
#include "startup.hpp"
#include "theme.hpp"
#include <QApplication>
#include <QCheckBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QLabel>
#include <QMenu>
#include <QPainter>
#include <QPushButton>
#include <QScreen>
#include <QSettings>
#include <QVBoxLayout>
#include <algorithm>

namespace lab {
namespace {
constexpr auto kSplashKey = "startup/showSplash";
constexpr int kWidth = 800;
constexpr int kHeight = 476;

bool showSplash() { return QSettings{}.value(kSplashKey, true).toBool(); }

void preferences(QWidget& window) {
    QDialog dialog(&window);
    dialog.setWindowTitle(QObject::tr("Preferences"));
    auto* layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(22, 18, 22, 18);
    layout->setSpacing(13);
    auto* section = new QLabel(QObject::tr("Startup"));
    section->setObjectName("emptyTitle");
    layout->addWidget(section);
    auto* splash = new QCheckBox(QObject::tr("Show the splash screen when SAGE·Lab starts"));
    splash->setChecked(showSplash());
    layout->addWidget(splash);
    layout->addSpacing(10);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel | QDialogButtonBox::Ok);
    buttons->button(QDialogButtonBox::Ok)->setProperty("primary", true);
    layout->addWidget(buttons);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (dialog.exec() == QDialog::Accepted)
        QSettings{}.setValue(kSplashKey, splash->isChecked());
}
} // namespace

void addPreferences(QMenu& edit, QWidget& window) {
    auto* action = new QAction(QObject::tr("Preferences…"), &edit);
    action->setMenuRole(QAction::PreferencesRole);
    action->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_Comma));
    QObject::connect(action, &QAction::triggered, &window, [&window] { preferences(window); });
    edit.addSeparator();
    edit.addAction(action);
}

std::unique_ptr<StartupSplash> StartupSplash::begin() {
    if (!showSplash()) return {};
    auto splash = std::unique_ptr<StartupSplash>(new StartupSplash);
    if (splash->art_.isNull()) return {};
    splash->advance(6, tr("Preparing the editor…"));
    splash->show();
    // Let the window system expose the first paint before synchronous engine setup.
    // Later milestones repaint directly, without reentering the editor's event loop.
    QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
    return splash;
}

StartupSplash::StartupSplash()
    : QWidget(nullptr, Qt::SplashScreen | Qt::WindowStaysOnTopHint),
      art_(":/startup/SAGE-Lab-Splash.png") {
    setAttribute(Qt::WA_QuitOnClose, false);
    setAttribute(Qt::WA_ShowWithoutActivating);
    setAttribute(Qt::WA_OpaquePaintEvent);
    setWindowTitle("SAGE·Lab");
    const auto bounds = screen()->availableGeometry();
    const auto size = QSize(kWidth, kHeight).boundedTo(bounds.size() * 0.9);
    setFixedSize(QSize(kWidth, kHeight).scaled(size, Qt::KeepAspectRatio));
    move(bounds.center() - rect().center());
    // Filter the full-resolution still once, at the backing store's pixel density.
    const int pixels = qRound(width() * devicePixelRatioF());
    if (pixels < art_.width()) art_ = art_.scaledToWidth(pixels, Qt::SmoothTransformation);
}

void StartupSplash::advance(int percent, const QString& status) {
    percent_ = std::clamp(percent, 0, 100);
    status_ = status;
    setAccessibleName(tr("SAGE·Lab — %1 %2%").arg(status_).arg(percent_));
    repaint();
}

void StartupSplash::setGraphics(const QString& description) {
    graphics_ = description;
}

void StartupSplash::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
    p.scale(width() / double(kWidth), height() / double(kHeight));
    p.drawPixmap(QRect(0, 0, kWidth, 450), art_);

    // The wordmark is part of the 16:9 Bloodshot still. Keep the metadata
    // within its column, even on devices with long driver-supplied names.
    auto type = font();
    if (!theme::splashFont().isEmpty()) type.setFamily(theme::splashFont());
    type.setPixelSize(15);
    type.setWeight(QFont::Medium);
    p.setFont(type);
    p.setPen(QColor(0xe4e4f4));
    p.drawText(QRect(430, 265, 302, 22), Qt::AlignCenter, tr("Version %1").arg(SAGELAB_VERSION));
    type.setPixelSize(13);
    type.setWeight(QFont::Normal);
    p.setFont(type);
    p.setPen(QColor(0xb5b6cc));
    p.drawText(QRect(430, 290, 302, 20), Qt::AlignCenter,
               p.fontMetrics().elidedText(graphics_, Qt::ElideRight, 300));

    QLinearGradient panel(0, 406, kWidth, kHeight);
    panel.setColorAt(0, QColor(0x1e2033));
    panel.setColorAt(0.55, QColor(0x161925));
    panel.setColorAt(1, QColor(0x121620));
    p.fillRect(0, 406, kWidth, 70, panel);
    p.fillRect(0, 406, kWidth, 1, QColor(203, 209, 255, 36));

    type.setPixelSize(14);
    type.setWeight(QFont::Medium);
    p.setFont(type);
    p.setPen(QColor(0xf1f2fb));
    p.drawText(QRect(24, 420, 680, 21), Qt::AlignVCenter | Qt::AlignLeft,
               p.fontMetrics().elidedText(status_, Qt::ElideRight, 680));
    p.setPen(QColor(0xd3d6e7));
    p.drawText(QRect(704, 420, 72, 21), Qt::AlignVCenter | Qt::AlignRight, tr("%1%").arg(percent_));

    const QRectF track(24, 451, kWidth - 48, 5);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(0x363a49));
    p.drawRoundedRect(track, 2.5, 2.5);
    if (!percent_) return;
    QRectF fill = track;
    fill.setWidth(track.width() * percent_ / 100.0);
    QLinearGradient color(fill.topLeft(), fill.topRight());
    color.setColorAt(0, QColor(0x945cf2));
    color.setColorAt(0.44, QColor(0xb29aff));
    color.setColorAt(1, QColor(0x68deed));
    p.setBrush(color);
    for (int i = 6; i > 0; --i) {
        p.setOpacity(0.009 * (7 - i));
        p.drawRoundedRect(fill.adjusted(-i, -i, i, i), 2.5 + i, 2.5 + i);
    }
    p.setOpacity(1);
    p.drawRoundedRect(fill, 2.5, 2.5);
}
} // namespace lab
