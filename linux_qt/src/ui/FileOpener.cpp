#include "FileOpener.h"

#include "MainWindow.h"

#include <QApplication>
#include <QFileOpenEvent>

bool FileOpener::eventFilter(QObject *watched, QEvent *event)
{
    if (event->type() != QEvent::FileOpen)
        return QObject::eventFilter(watched, event);
    const QString path = static_cast<QFileOpenEvent *>(event)->file();
    if (path.isEmpty())
        return false;
    // In place of the blank chart the app starts with, if that's still untouched.
    MainWindow *blank = nullptr;
    for (QWidget *w : QApplication::topLevelWidgets())
        if (auto *m = qobject_cast<MainWindow *>(w); m && m->isVisible() && m->document()->isPristine())
            blank = m;
    MainWindow::open(path, blank);
    return true;
}
