// SPDX-License-Identifier: MPL-2.0
#pragma once
#include <QPixmap>
#include <QWidget>
#include <memory>

class QMenu;

namespace lab {
void addPreferences(QMenu& edit, QWidget& window);

class StartupSplash final : public QWidget {
public:
    static std::unique_ptr<StartupSplash> begin();
    void advance(int percent, const QString& status);
    void setGraphics(const QString& description);

private:
    StartupSplash();
    void paintEvent(QPaintEvent*) override;
    QPixmap art_;
    QString status_, graphics_;
    int percent_{};
};
} // namespace lab
