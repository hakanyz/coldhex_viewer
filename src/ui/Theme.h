#ifndef COLDHEX_UI_THEME_H
#define COLDHEX_UI_THEME_H

#include <QColor>
#include <QFont>

#include <vector>

class QApplication;

// Colors that code needs; everything else is in resources/style.qss.
namespace theme {

inline constexpr QColor Text(0xE0, 0xE0, 0xE0);
inline constexpr QColor DimText(0x9A, 0x9D, 0xA3);
inline constexpr QColor ChangedText(0xFF, 0xD8, 0x66);
inline constexpr QColor ChangedBackground(0x4A, 0x3F, 0x1C);
inline constexpr QColor Good(0x5C, 0xC9, 0x8A);
inline constexpr QColor Info(0x4F, 0xA3, 0xE0);
inline constexpr QColor Warning(0xF2, 0xA9, 0x00);
inline constexpr QColor Error(0xE5, 0x64, 0x5A);
inline constexpr QColor Header(0x2B, 0x2D, 0x30); // as QDockWidget::title
inline constexpr QColor HeaderHover(0x3B, 0x3E, 0x43);

// Easy to tell apart on the dark background.
const std::vector<QColor> &plotColors();

const QFont &fixedFont();
void apply(QApplication &application);

} // namespace theme

#endif // COLDHEX_UI_THEME_H
