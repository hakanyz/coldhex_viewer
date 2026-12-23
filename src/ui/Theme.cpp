#include "ui/Theme.h"

#include <QApplication>
#include <QFile>
#include <QFontDatabase>
#include <QPalette>
#include <QStyleFactory>

const std::vector<QColor> &theme::plotColors()
{
    static const std::vector<QColor> colors{
        QColor(0x4F, 0xA3, 0xE0), QColor(0xF2, 0xA9, 0x00), QColor(0x5C, 0xC9, 0x8A),
        QColor(0xD7, 0x7B, 0xE0), QColor(0xE5, 0x64, 0x5A), QColor(0x4D, 0xD0, 0xD0),
        QColor(0xC9, 0xD1, 0x4F), QColor(0xA0, 0x8C, 0xF0),
    };
    return colors;
}

const QFont &theme::fixedFont()
{
    static const QFont font = [] {
        QFont result = QFontDatabase::systemFont(QFontDatabase::FixedFont);
        if (QFontDatabase::families().contains(QLatin1String("Consolas"))) {
            result.setFamily(QStringLiteral("Consolas"));
        }
        result.setPointSizeF(QApplication::font().pointSizeF() + 0.5);
        return result;
    }();
    return font;
}

void theme::apply(QApplication &application)
{
    application.setStyle(QStyleFactory::create(QStringLiteral("Fusion")));

    // The palette covers what the style sheet does not, such as dialogs.
    const QColor window(0x20, 0x21, 0x24);
    const QColor base(0x1A, 0x1A, 0x1C);
    const QColor button(0x3B, 0x3E, 0x43);
    const QColor disabled(0x6B, 0x6E, 0x73);
    QPalette palette;
    palette.setColor(QPalette::Window, window);
    palette.setColor(QPalette::WindowText, Text);
    palette.setColor(QPalette::Base, base);
    palette.setColor(QPalette::AlternateBase, QColor(0x22, 0x23, 0x26));
    palette.setColor(QPalette::Text, Text);
    palette.setColor(QPalette::PlaceholderText, disabled);
    palette.setColor(QPalette::Button, button);
    palette.setColor(QPalette::ButtonText, Text);
    palette.setColor(QPalette::ToolTipBase, button);
    palette.setColor(QPalette::ToolTipText, Text);
    palette.setColor(QPalette::Highlight, QColor(0x2F, 0x4F, 0x73));
    palette.setColor(QPalette::HighlightedText, Qt::white);
    palette.setColor(QPalette::Link, Info);
    for (const auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText}) {
        palette.setColor(QPalette::Disabled, role, disabled);
    }
    application.setPalette(palette);

    QFile sheet(QStringLiteral(":/style.qss"));
    if (sheet.open(QIODevice::ReadOnly)) {
        application.setStyleSheet(QString::fromUtf8(sheet.readAll()));
    }
}
