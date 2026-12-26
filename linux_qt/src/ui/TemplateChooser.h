#pragma once

#include "model/TemplateLibrary.h"

#include <QDialog>
#include <QHash>
#include <QPointer>

class MainWindow;
class QButtonGroup;
class QDateEdit;
class QGridLayout;
class QLabel;
class QPushButton;
class QScrollArea;
class TemplateTile;

// File ▸ New from Template… (docs/spec/templates.md): Keynote's theme chooser, with the week
// the chart starts in. One window, reused, beside the documents rather than belonging to one.
class TemplateChooser : public QDialog
{
    Q_OBJECT
public:
    // The window, opening on this week. `from` is the document window it was asked for in,
    // which the chart takes the place of when it's an untouched new one.
    static TemplateChooser *show(MainWindow *from);

    // What's chosen, or nothing.
    const ChartTemplate *selected() const;

    // Rereads the templates, keeping the choice where it's still there, and otherwise
    // choosing the first.
    void reload();

public slots:
    // Starts a chart from what's chosen, and closes.
    void accept() override;

protected:
    bool event(QEvent *e) override;
    bool eventFilter(QObject *watched, QEvent *e) override;

private:
    TemplateChooser();
    void choose(const QString &path);
    void rebuild();     // the tiles, from m_templates
    void layOutTiles(); // in as many columns as fit
    void drawNextPicture();
    void showMenu(const ChartTemplate &of, const QPoint &globalPos);
    void renameTemplate(const ChartTemplate &of);
    void deleteTemplate(const ChartTemplate &of);

    QVector<ChartTemplate> m_templates;
    QString m_chosen; // its path
    struct Picture {
        ChartProject project;
        QImage image;
    };
    QHash<QString, Picture> m_pictures; // by path
    bool m_drawing = false;

    QPointer<MainWindow> m_from;
    QScrollArea *m_scroll;
    QGridLayout *m_builtInGrid, *m_ownGrid;
    QLabel *m_noneOfYourOwn;
    QList<TemplateTile *> m_tiles; // in m_templates' order
    QButtonGroup *m_group;
    int m_columns = 0;
    QDateEdit *m_week;
    QPushButton *m_choose;
};
