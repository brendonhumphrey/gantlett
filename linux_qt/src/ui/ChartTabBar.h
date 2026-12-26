#pragma once

#include "doc/Document.h"

#include <QWidget>
#include <functional>

class QLineEdit;
class QTabBar;
class QToolButton;

// The Numbers-style strip of a document's charts, directly above the canvas: "+" at the
// leading end adds one after the tab in front, a click brings a tab forward, a
// double-click renames it in place, dragging reorders, and the context menu offers
// Rename, Duplicate, and Delete. Every change but switching is one undo step, named as
// on the Mac ("Add Chart", "Rename Chart"…); deleting asks nothing, being one undo away.
class ChartTabBar : public QWidget
{
    Q_OBJECT
public:
    explicit ChartTabBar(Document *doc, QWidget *parent = nullptr);

    void addChart();
    void duplicateChart(const QUuid &id);
    void deleteChart(const QUuid &id);
    void beginRename(const QUuid &id);
    // Offers Refresh from GitLab on the tabs `can` says yes to.
    void setRefresher(std::function<bool(const QUuid &)> can, std::function<void(const QUuid &)> refresh)
    {
        m_canRefresh = std::move(can);
        m_refresh = std::move(refresh);
    }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void rebuild();
    QUuid idAt(int index) const;
    void showMenu(const QPoint &pos);
    void finishRename(bool commit);

    Document *m_doc;
    QToolButton *m_add;
    QTabBar *m_tabs;
    QLineEdit *m_editor = nullptr;
    QUuid m_renaming;
    bool m_rebuilding = false;
    std::function<bool(const QUuid &)> m_canRefresh;
    std::function<void(const QUuid &)> m_refresh;
};
