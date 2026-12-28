// SPDX-License-Identifier: MPL-2.0
#include "startup.hpp"
#include "theme.hpp"
#include <QApplication>
#include <QCheckBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QMenu>
#include <QPushButton>
#include <QSettings>
#include <QTemporaryDir>
#include <QTimer>
#include <cstdio>

#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "Failed: %s\n", #expr); return 1; } } while (false)

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    lab::theme::apply(app);
    QTemporaryDir settings;
    CHECK(settings.isValid() && argc == 2);
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    app.setOrganizationName("SageStartupTest");
    app.setApplicationName("Lab");
    const QDir output(QString::fromLocal8Bit(argv[1]));
    CHECK(output.mkpath("."));

    auto splash = lab::StartupSplash::begin();
    CHECK(splash && splash->isVisible());
    const auto initial = splash->grab().toImage();
    splash->setGraphics("Apple M4 Pro  ·  Vulkan 1.3");
    splash->advance(78, "Preparing the viewport…");
    CHECK(splash->accessibleName().contains("78%"));
    const auto image = splash->grab().toImage();
    CHECK(image.save(output.filePath("splash.png")));
    const auto sample = [](const QImage& frame, int x) {
        return frame.pixelColor(frame.width() * x / 800, frame.height() * 454 / 476);
    };
    const auto left = sample(image, 45), right = sample(image, 590);
    CHECK(left.blue() > 200 && left.red() > left.green());
    CHECK(right.green() > 175 && right.blue() > 200 && right.red() < right.green());
    CHECK(sample(initial, 590).blue() < 100 && sample(image, 740).blue() < 100);
    splash->advance(100, "Ready");
    CHECK(sample(splash->grab().toImage(), 740).blue() > 200);
    splash.reset();

    QWidget window;
    QMenu edit;
    lab::addPreferences(edit, window);
    auto* action = edit.actions().last();
    CHECK(action->menuRole() == QAction::PreferencesRole);
    auto toggle = [&](bool expected, QDialogButtonBox::StandardButton choice) {
        bool matched = false;
        QTimer::singleShot(0, &window, [&] {
            auto* dialog = qobject_cast<QDialog*>(app.activeModalWidget());
            if (!dialog) return;
            auto* box = dialog->findChild<QCheckBox*>();
            auto* buttons = dialog->findChild<QDialogButtonBox*>();
            if (!box || !buttons || !buttons->button(choice)) { dialog->reject(); return; }
            matched = box->isChecked() == expected;
            dialog->grab().save(output.filePath("preferences.png"));
            box->click();
            buttons->button(choice)->click();
        });
        action->trigger();
        return matched;
    };
    CHECK(toggle(true, QDialogButtonBox::Cancel));
    CHECK(toggle(true, QDialogButtonBox::Ok));
    CHECK(!lab::StartupSplash::begin());
    CHECK(toggle(false, QDialogButtonBox::Ok));
    CHECK(lab::StartupSplash::begin());
    std::puts("PASS startup artwork, progress, Preferences cancel, disable and re-enable");
}
