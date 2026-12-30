// SPDX-License-Identifier: MPL-2.0
// SAGE·Lab visual language: a neutral graphite workspace that keeps the
// viewport the brightest thing on screen, a single interaction accent, and
// semantic colours reserved for axes, asset types and log severity.
#pragma once
#include <QColor>
class QApplication;

namespace lab::theme {
// Surfaces, darkest to lightest.
inline const QColor gutter{0x111214};   // separators, window chrome
inline const QColor base{0x18191c};     // inputs, list backgrounds
inline const QColor panel{0x1f2024};    // panel bodies
inline const QColor raised{0x26282d};   // headers, toolbars, cards
inline const QColor control{0x2e3036};  // buttons
inline const QColor hover{0x373a41};
inline const QColor border{0x34363d};
// Text.
inline const QColor text{0xd9dbe1};
inline const QColor textDim{0x9398a3};
inline const QColor textFaint{0x818690};
// Interaction accent.
inline const QColor accent{0x3d8ef0};
inline const QColor accentHi{0x62a6f5};
inline const QColor selection{0x24456b};
inline const QColor primary{0x205da0};
inline const QColor primaryHover{0x2566a8};
// Semantic.
inline const QColor axisX{0xe5534b};
inline const QColor axisY{0x7cc354};
inline const QColor axisZ{0x4b8ff0};
inline const QColor mesh{0xe7a04b};
inline const QColor texture{0xb37ff0};
inline const QColor material{0x3fc6a8};
inline const QColor shader{0xea6f9f};
inline const QColor ok{0x4fc27d};
inline const QColor warning{0xe7b84b};
inline const QColor error{0xef5f5f};

inline constexpr int minimumScale = 75, maximumScale = 200, bodySize = 12;
int scalePercent();
int scaled(int pixels);
QString codeFont();
QString splashFont();
QString readingFont();
void apply(QApplication& app);
} // namespace lab::theme
