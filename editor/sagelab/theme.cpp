// SPDX-License-Identifier: MPL-2.0
#include "theme.hpp"
#include <QApplication>
#include <QFont>
#include <QFontDatabase>
#include <QPalette>
#include <QRegularExpression>
#include <QSettings>
#include <QStyleFactory>
#include <algorithm>

namespace lab::theme {
namespace {
int scale = 100;
QString codeFamily, readingFamily, splashFamily;

QString fontFamily(const QString& path) {
    const auto id = QFontDatabase::addApplicationFont(":/lab-fonts/" + path);
    return QFontDatabase::applicationFontFamilies(id).value(0);
}
}
int scalePercent() { return scale; }
int scaled(int pixels) { return qRound(pixels * scale / 100.0); }
QString codeFont() { return codeFamily.isEmpty() ? QFontDatabase::systemFont(QFontDatabase::FixedFont).family() : codeFamily; }
QString splashFont() { return splashFamily; }
QString readingFont() { return readingFamily; }

void apply(QApplication& app) {
    scale = std::clamp(QSettings{}.value("appearance/scale", 100).toInt(), minimumScale, maximumScale);
    app.setStyle(QStyleFactory::create("Fusion"));
    QFont font = app.font();
    const auto inter = fontFamily("Inter/docs/font-files/InterVariable.ttf");
    const auto noto = fontFamily("NotoSansJP/NotoSansJP-VF.otf");
    if (!inter.isEmpty()) font.setFamily(inter);
    if (!noto.isEmpty()) {
        font.setFamilies({font.family(), noto});
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
        for (const auto script : {QChar::Script_Han, QChar::Script_Hiragana, QChar::Script_Katakana})
            QFontDatabase::setApplicationFallbackFontFamilies(script, {noto});
#endif
    }
    codeFamily = fontFamily("MapleMono/MapleMono-Regular.ttf");
    readingFamily = fontFamily("Newsreader/Newsreader.ttf");
    splashFamily = fontFamily("Gruppo/Gruppo-Regular.ttf");
    font.setPixelSize(scaled(bodySize));
    app.setFont(font);

    QPalette p;
    p.setColor(QPalette::Window, panel);
    p.setColor(QPalette::WindowText, text);
    p.setColor(QPalette::Base, base);
    p.setColor(QPalette::AlternateBase, QColor(0x1c1d21));
    p.setColor(QPalette::Text, text);
    p.setColor(QPalette::PlaceholderText, textFaint);
    p.setColor(QPalette::Button, control);
    p.setColor(QPalette::ButtonText, text);
    p.setColor(QPalette::BrightText, Qt::white);
    p.setColor(QPalette::Highlight, primary);
    p.setColor(QPalette::HighlightedText, Qt::white);
    p.setColor(QPalette::Link, accentHi);
    p.setColor(QPalette::ToolTipBase, raised);
    p.setColor(QPalette::ToolTipText, text);
    p.setColor(QPalette::Light, hover);
    p.setColor(QPalette::Midlight, control);
    p.setColor(QPalette::Mid, border);
    p.setColor(QPalette::Dark, gutter);
    p.setColor(QPalette::Shadow, Qt::black);
    for (auto role : {QPalette::Text, QPalette::WindowText, QPalette::ButtonText})
        p.setColor(QPalette::Disabled, role, textFaint);
    app.setPalette(p);

    QString sheet = QStringLiteral(R"(
QMainWindow { background:#111214; }
QMainWindow::separator { background:#111214; width:3px; height:3px; }
QMainWindow::separator:hover { background:#3d8ef0; }
QToolTip { background:#26282d; color:#d9dbe1; border:1px solid #3a3d45; padding:4px 6px; }

/* Menus */
QMenuBar { background:#18191c; border-bottom:1px solid #111214; padding:2px 4px; }
QMenuBar::item { color:#b9bdc6; padding:4px 9px; border-radius:4px; background:transparent; }
QMenuBar::item:selected { background:#2e3036; color:#ffffff; }
QMenu { background:#222428; border:1px solid #393c44; padding:5px; }
QMenu::item { padding:5px 28px 5px 24px; border-radius:4px; color:#d9dbe1; }
QMenu::item:selected { background:#205da0; color:#ffffff; }
QMenu::item:disabled { color:#62666f; }
QMenu::separator { height:1px; background:#34363d; margin:5px 8px; }
QMenu::icon { padding-left:6px; }

/* Main toolbar */
QToolBar#mainBar { background:#1b1c20; border:0; border-bottom:1px solid #111214; padding:4px 8px; spacing:4px; }
QToolBar#mainBar QToolButton { color:#c9ccd3; padding:4px 8px; border-radius:5px; border:1px solid transparent; }
QToolBar#mainBar QToolButton:hover { background:#2e3036; border-color:#3a3d45; }
QToolBar#mainBar::separator { background:#2e3036; width:1px; margin:6px 6px; }
QLabel#brand { color:#e8ecf2; font-weight:600; font-size:13px; letter-spacing:2px; padding:0 4px 0 2px; }
QLabel#brandSub { color:#62666f; font-size:11px; padding-right:8px; }
QToolButton#primary { background:#205da0; color:#ffffff; border-radius:5px; padding:4px 12px; font-weight:600; }
QToolButton#primary:hover { background:#2566a8; }

/* Segmented control (workspaces, filters) */
QWidget#segmented { background:#141518; border:1px solid #2b2d33; border-radius:6px; }
QWidget#segmented QToolButton { border:0; border-radius:4px; padding:3px 10px; color:#9398a3; background:transparent; }
QWidget#segmented QToolButton:hover { color:#d9dbe1; }
QWidget#segmented QToolButton:checked { background:#2e3036; color:#ffffff; }

/* Dock panels: the tab strip is the title bar */
QDockWidget { color:#d9dbe1; }
QWidget#panelHeader { background:#1b1c20; border-bottom:1px solid #111214; }
QWidget#panelHeader { min-height:30px; }
QToolButton#panelTab { background:transparent; color:#8d929d; padding:7px 12px 5px 12px; border:0; border-bottom:2px solid transparent; border-radius:0; font-weight:600; }
QToolButton#panelTab:hover { color:#d9dbe1; }
QToolButton#panelTab:checked { color:#ffffff; border-bottom:2px solid #3d8ef0; }
QWidget#panelHeader QToolButton:!checkable { border:0; border-radius:4px; padding:3px; background:transparent; }
QWidget#panelHeader QToolButton:!checkable:hover { background:#2e3036; }
QWidget#panelBody { background:#1f2024; }

/* Secondary toolbars inside panels */
QWidget#strip { background:#1f2024; border-bottom:1px solid #18191c; }
QWidget#strip QToolButton, QToolButton#flat { border:1px solid transparent; border-radius:4px; padding:3px 6px; color:#b9bdc6; background:transparent; }
QWidget#strip QToolButton:hover, QToolButton#flat:hover { background:#2e3036; border-color:#3a3d45; color:#ffffff; }
QWidget#strip QToolButton:checked { background:#24456b; border-color:#2f5a8c; color:#ffffff; }

/* Inputs */
QLineEdit, QAbstractSpinBox, QComboBox { background:#141518; border:1px solid #2e3036; border-radius:4px; padding:3px 6px; color:#d9dbe1; selection-background-color:#205da0; min-height:16px; }
QLineEdit:hover, QAbstractSpinBox:hover, QComboBox:hover { border-color:#41444d; }
QLineEdit:focus, QAbstractSpinBox:focus, QComboBox:focus { border-color:#3d8ef0; }
QLineEdit#search { border-radius:12px; padding-left:4px; background:#18191c; }
QLineEdit#nameEdit { font-size:13px; font-weight:600; background:transparent; border-color:transparent; padding-left:2px; }
QLineEdit#nameEdit:hover { border-color:#34363d; }
QLineEdit#nameEdit:focus { background:#141518; border-color:#3d8ef0; }
QComboBox::drop-down { border:0; width:18px; }
QComboBox QAbstractItemView { background:#222428; border:1px solid #393c44; selection-background-color:#3d8ef0; outline:0; }
QAbstractSpinBox { padding-right:4px; }

QPushButton { background:#2e3036; border:1px solid #393c44; border-radius:4px; padding:5px 12px; color:#d9dbe1; }
QPushButton:hover { background:#373a41; border-color:#474a53; }
QPushButton:pressed { background:#24456b; }
QPushButton:disabled { color:#62666f; background:#24262b; border-color:#2b2d33; }
QPushButton#ghost { background:transparent; border:1px dashed #3a3d45; color:#9398a3; }
QPushButton#ghost:hover { border-color:#3d8ef0; color:#ffffff; }

QCheckBox { spacing:7px; color:#c9ccd3; }
QCheckBox::indicator { width:14px; height:14px; border-radius:3px; border:1px solid #474a53; background:#141518; }
QCheckBox::indicator:hover { border-color:#3d8ef0; }
QCheckBox::indicator:checked { background:#3d8ef0; border-color:#3d8ef0; image:none; }

QSlider::groove:horizontal { height:4px; background:#141518; border-radius:2px; }
QSlider::sub-page:horizontal { background:#3d8ef0; border-radius:2px; }
QSlider::handle:horizontal { background:#e4e7ec; width:12px; height:12px; margin:-4px 0; border-radius:6px; }
QSlider::handle:horizontal:hover { background:#ffffff; }

/* Trees, lists, tables */
QTreeView, QListView, QTableView, QTextEdit, QPlainTextEdit { background:#1f2024; border:0; outline:0; color:#d9dbe1; }
QTreeView::item, QListView::item { padding:2px 0; border:0; }
QTreeView::item:hover, QListView::item:hover { background:#272a30; }
QTreeView::item:selected, QListView::item:selected, QTableView::item:selected { background:#24456b; color:#ffffff; }
QTreeView::branch { background:transparent; }
QHeaderView::section { background:#1f2024; color:#7c818c; border:0; border-bottom:1px solid #2b2d33; padding:4px 6px; font-size:11px; }
QListView#tiles::item { border-radius:6px; padding:4px; margin:2px; }
QListView#tiles::item:selected { background:#24456b; border:1px solid #3d8ef0; }

/* Scroll bars: thin and quiet */
QScrollBar:vertical { background:transparent; width:10px; margin:0; }
QScrollBar:horizontal { background:transparent; height:10px; margin:0; }
QScrollBar::handle:vertical { background:#363940; min-height:24px; border-radius:3px; margin:2px; }
QScrollBar::handle:horizontal { background:#363940; min-width:24px; border-radius:3px; margin:2px; }
QScrollBar::handle:hover { background:#4a4e57; }
QScrollBar::add-line, QScrollBar::sub-line { width:0; height:0; }
QScrollBar::add-page, QScrollBar::sub-page { background:transparent; }
QScrollArea { border:0; background:#1f2024; }

/* Inspector cards */
QWidget#sectionHeader { background:#26282d; border-top:1px solid #2f3238; }
QToolButton#sectionToggle { border:0; color:#e4e7ec; font-weight:600; padding:5px 4px; background:transparent; text-align:left; }
QWidget#sectionBody { background:#1f2024; }
QLabel#propLabel { color:#9398a3; }
QLabel#dim { color:#7c818c; }
QLabel#mono { color:#9398a3; font-family:"Menlo","Consolas","DejaVu Sans Mono",monospace; font-size:11px; }
QLabel#caption { color:#62666f; font-size:10px; font-weight:600; letter-spacing:1px; }
QLabel#emptyTitle { color:#9398a3; font-size:13px; font-weight:600; }
QLabel#emptyHint { color:#62666f; }
QLabel#badge { color:#e7b84b; border:1px solid #5a4a24; border-radius:3px; padding:0 4px; font-size:9px; font-weight:700; letter-spacing:1px; }

/* World panel */
QToolButton#tile { background:#26282d; border:1px solid #2f3238; border-radius:5px; padding:4px 2px 3px 2px; color:#b9bdc6; font-size:11px; }
QToolButton#tile:hover { background:#2e3036; border-color:#474a53; color:#ffffff; }
QToolButton#tile:checked { background:#24456b; border-color:#3d8ef0; color:#ffffff; }
QToolButton#tile:disabled { background:#222428; border-color:#2b2d33; color:#62666f; }
QPushButton[primary="true"] { background:#205da0; border-color:#205da0; color:#ffffff; font-weight:600; }
QPushButton[primary="true"]:hover { background:#2566a8; border-color:#2566a8; }
QPushButton[primary="true"]:disabled { background:#24262b; border-color:#2b2d33; color:#62666f; }
QPushButton:checked { background:#24456b; border-color:#3d8ef0; color:#ffffff; }
QLabel#notice { color:#c9ccd3; background:#26282d; border-left:2px solid #474a53; padding:5px 8px; }
QLabel#notice[tone="busy"] { border-left-color:#e7b84b; }
QLabel#notice[tone="ok"] { border-left-color:#4fc27d; }
QLabel#notice[tone="error"] { border-left-color:#ef5f5f; }
QSlider::sub-page:horizontal:disabled { background:#34363d; }
QSlider::handle:horizontal:disabled { background:#474a53; }
QLineEdit:disabled, QAbstractSpinBox:disabled, QComboBox:disabled { color:#62666f; background:#1b1c20; border-color:#26282d; }
QCheckBox:disabled { color:#62666f; }
QCheckBox::indicator:disabled { background:#1b1c20; border-color:#34363d; }
QCheckBox::indicator:checked:disabled { background:#474a53; border-color:#474a53; }

/* Viewport frame */
QWidget#viewHeader { background:#1b1c20; border-bottom:1px solid #111214; }
QWidget#viewHeader QLabel { color:#9398a3; }
QWidget#toolRail { background:#1b1c20; border-right:1px solid #111214; }
QWidget#toolRail QToolButton { border:1px solid transparent; border-radius:5px; padding:4px; background:transparent; }
QWidget#toolRail QToolButton:hover { background:#2e3036; }
QWidget#toolRail QToolButton:checked { background:#24456b; border-color:#3d8ef0; }
QFrame#viewFrame { background:#0d0e10; border:1px solid #111214; }

/* Status bar */
QStatusBar { background:#18191c; color:#9398a3; border-top:1px solid #111214; font-size:11px; }
QStatusBar::item { border:0; }
QStatusBar QLabel { color:#9398a3; padding:0 8px; font-size:11px; }
)");
    sheet.replace("#62666f", textFaint.name());
    if (scale != 100) {
        static const QRegularExpression pixels(R"((\d+)px)");
        QString resized;
        qsizetype offset = 0;
        for (const auto& match : pixels.globalMatch(sheet)) {
            resized += QStringView(sheet).sliced(offset, match.capturedStart() - offset);
            resized += QString::number(scaled(match.captured(1).toInt())) + "px";
            offset = match.capturedEnd();
        }
        sheet = resized + QStringView(sheet).sliced(offset);
    }
    app.setStyleSheet(sheet);
}
} // namespace lab::theme
