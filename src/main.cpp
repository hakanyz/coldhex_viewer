#include "ui/MainWindow.h"
#include "ui/Theme.h"

#include <QApplication>
#include <QFileInfo>
#include <QStandardPaths>

namespace {

// Beside the program, or where a Linux package puts it.
QString chipFolder()
{
    const QString folder = QApplication::applicationDirPath();
    const QString beside = folder + QStringLiteral("/chips");
    return QFileInfo::exists(beside) ? beside
                                     : folder + QStringLiteral("/../share/coldhex-viewer/chips");
}

} // namespace

int main(int argc, char *argv[])
{
    QApplication application(argc, argv);
    QApplication::setApplicationName(QStringLiteral("ColdHex Viewer"));
    QApplication::setApplicationVersion(QStringLiteral(COLDHEX_VERSION));
    theme::apply(application);

    MainWindow window;
    window.useSettings(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation));
    window.useChips(chipFolder());
    window.show();

    // An .elf file can be given on the command line.
    const QStringList arguments = QApplication::arguments();
    if (arguments.size() > 1) {
        window.openElf(arguments.at(1));
    } else {
        window.openLastElf();
    }
    return QApplication::exec();
}
