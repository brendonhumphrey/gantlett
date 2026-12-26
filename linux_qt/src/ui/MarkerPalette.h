#pragma once

#include "doc/Document.h"

#include <QIcon>
#include <QWidget>

class QListWidget;

// The chart's markers, listed under Resources. "+" adds a flag or a level marker; dragging
// one onto a task, milestone, or summary puts it there (a level marker at its drop level);
// clicking one selects it, which routes the inspector to its definition; its context menu
// deletes it, and with it every value for it.
class MarkerPalette : public QWidget
{
    Q_OBJECT
public:
    static constexpr const char *kMarkerMime = "application/x-gantlett-marker";

    explicit MarkerPalette(Document *doc, QWidget *parent = nullptr);

    void addMarker(MarkerKind kind);
    void deleteMarker(const QUuid &id);

    // A marker's chip as an icon, drawn at its strongest by the renderer's own chip code.
    static QIcon chipIcon(const MarkerDefinition &d, int size = 18);

private:
    void rebuild();
    void syncSelection();

    Document *m_doc;
    QListWidget *m_list;
};
