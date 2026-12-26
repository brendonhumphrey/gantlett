#include "render/PasteboardMac.h"
#include "ui/FileOpener.h"
#include "ui/Icons.h"
#include "ui/MacLook.h"
#include "ui/MainWindow.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QTimer>

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("Gantlett"));
    QApplication::setOrganizationName(QStringLiteral("Gantlett"));
    QApplication::setApplicationVersion(QStringLiteral(GANTLETT_VERSION));
    QApplication::setDesktopFileName(QStringLiteral("gantlett"));
#ifndef Q_OS_MACOS
    QApplication::setWindowIcon(Icons::app()); // a Mac takes it from the app's bundle
#endif
#ifdef Q_OS_MACOS
    PasteboardMac::registerTypes();
    MacLook::apply(app);
#endif
    FileOpener opener;
    app.installEventFilter(&opener);

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("Visually oriented Gantt chart planner"));
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addPositionalArgument(QStringLiteral("files"), QStringLiteral("Charts to open."), QStringLiteral("[files...]"));
    parser.process(app);

    int opened = 0;
    for (const QString &path : parser.positionalArguments())
        if (MainWindow::open(path))
            ++opened;
    const auto startBlank = [] {
        for (QWidget *w : QApplication::topLevelWidgets())
            if (qobject_cast<MainWindow *>(w))
                return;
        (new MainWindow)->show();
    };
#ifdef Q_OS_MACOS
    // A chart opened from Finder arrives just after launch, so it's given the chance to come first.
    if (opened == 0)
        QTimer::singleShot(150, &app, startBlank);
#else
    if (opened == 0)
        startBlank();
#endif
    return app.exec();
}
