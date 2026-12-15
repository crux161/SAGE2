// SPDX-License-Identifier: MPL-2.0
#pragma once
#include <QApplication>
#include <QPalette>
#include <QStyleFactory>
inline void apply_workspace_theme(QApplication& app) {
    app.setStyle(QStyleFactory::create("Fusion"));
    QPalette p;
    p.setColor(QPalette::Window,QColor("#25272a"));
    p.setColor(QPalette::WindowText,QColor("#dedfe2"));
    p.setColor(QPalette::Base,QColor("#1d1f22"));
    p.setColor(QPalette::AlternateBase,QColor("#232529"));
    p.setColor(QPalette::Text,QColor("#dedfe2"));
    p.setColor(QPalette::Button,QColor("#303338"));
    p.setColor(QPalette::ButtonText,QColor("#dedfe2"));
    p.setColor(QPalette::Highlight,QColor("#345b7b"));
    p.setColor(QPalette::HighlightedText,QColor("#ffffff"));
    p.setColor(QPalette::ToolTipBase,QColor("#303338"));
    p.setColor(QPalette::ToolTipText,QColor("#ffffff"));
    p.setColor(QPalette::Disabled,QPalette::Text,QColor("#777c84"));
    p.setColor(QPalette::Disabled,QPalette::ButtonText,QColor("#777c84"));
    app.setPalette(p);
    app.setStyleSheet(R"(
        QMainWindow::separator { background:#15171a; width:4px; height:4px; }
        QDockWidget { font-size:12px; }
        QDockWidget::title { background:#2c2f34; padding:5px 7px; border-bottom:1px solid #15171a; }
        QTreeWidget, QTableWidget, QTextEdit { border:0; font-size:12px; }
        QTreeWidget::item { height:26px; }
        QTreeWidget::item:selected, QTableWidget::item:selected { background:#345b7b; }
        QHeaderView::section { background:#282b2f; color:#aeb4bd; border:0; border-bottom:1px solid #383c42; padding:5px; }
        QToolBar { background:#292c30; border:0; border-bottom:1px solid #15171a; spacing:5px; padding:4px; }
        QToolButton { border:1px solid transparent; border-radius:3px; padding:5px 8px; }
        QToolButton:hover { background:#383d44; border-color:#49515b; }
        QStatusBar { background:#202226; color:#aeb4bd; font-size:11px; }
        QTabBar::tab { background:#282b2f; color:#aeb4bd; padding:6px 15px; border-top:2px solid transparent; }
        QTabBar::tab:selected { background:#30343a; color:#fff; border-top:2px solid #70a7cf; }
        QDoubleSpinBox { background:#1d1f22; border:1px solid #3c4149; border-radius:2px; padding:4px; }
        QLabel#section { color:#b8c3cf; font-weight:bold; padding-top:10px; }
        QLabel#brand { color:#d8e5f1; font-weight:bold; letter-spacing:2px; padding:0 12px 0 4px; }
    )");
}
