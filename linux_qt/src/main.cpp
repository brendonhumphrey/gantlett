#include "ui/Icons.h"
#include "ui/MainWindow.h"

#include <QApplication>
#include <QCommandLineParser>

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("Gantlett"));
    QApplication::setOrganizationName(QStringLiteral("Gantlett"));
    QApplication::setApplicationVersion(QStringLiteral(GANTLETT_VERSION));
    QApplication::setDesktopFileName(QStringLiteral("gantlett"));
    QApplication::setWindowIcon(Icons::app());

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
    if (opened == 0)
        (new MainWindow)->show();
    return app.exec();
}
