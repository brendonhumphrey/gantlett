#pragma once

#include "doc/Document.h"

#include <QWidget>

class QListWidget;
class QListWidgetItem;

// The project's resources, listed under the object palette. "+" adds one ("Resource",
// "Resource-1"…); dragging one onto a task's bar allocates it there; clicking one selects
// it, which routes the inspector to its editor; its context menu deletes it, withdrawing
// it from every task. Resources aren't canvas objects, so this list is where they live.
class ResourcePalette : public QWidget
{
    Q_OBJECT
public:
    static constexpr const char *kResourceMime = "application/x-gantlett-resource";

    explicit ResourcePalette(Document *doc, QWidget *parent = nullptr);

    void addResource();
    void deleteResource(const QUuid &id);

signals:
    // A resource was just added with "+", so its name can be typed at once (v0.68).
    void resourceAdded(const QUuid &id);

private:
    void rebuild();
    void syncSelection();

    Document *m_doc;
    QListWidget *m_list;
    bool m_rebuilding = false;
};

// A palette's collapsible heading. Whether it's open is remembered across launches, so
// the resources list isn't always pushed below the fold by nine object entries.
class PaletteSection : public QWidget
{
    Q_OBJECT
public:
    PaletteSection(const QString &title, const QString &settingsKey, QWidget *content, QWidget *accessory = nullptr,
                   QWidget *parent = nullptr);
};
