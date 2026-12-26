#pragma once

#include <QWidget>

class QTextBrowser;
class QTreeWidget;
class QTreeWidgetItem;

// Help ▸ Gantlett Help (F1): the help pages compiled into the app (help/, built
// by help/build.py from the pages both platforms share), the contents down the
// side and the page beside it, with back and forward. One window, reused.
class HelpWindow : public QWidget
{
    Q_OBJECT
public:
    // The window, created the first time it's asked for, showing `page` (a
    // slug such as "linking"), or the contents page when empty.
    static HelpWindow *show(const QString &page = {});

    // The page showing, as its slug.
    QString currentPage() const;

private:
    explicit HelpWindow(QWidget *parent = nullptr);
    void open(const QString &slug);
    void selectInContents(const QString &slug);

    QTreeWidget *m_contents;
    QTextBrowser *m_browser;
};
