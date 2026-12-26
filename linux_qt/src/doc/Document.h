#pragma once

#include "model/ChartProject.h"

#include <QList>
#include <QObject>
#include <QUndoStack>
#include <functional>

// What the canvas and inspector currently act on. Not part of undo history.
struct Selection {
    QList<QUuid> items;  // in selection order; the first is the "primary"
    QUuid dependency;
    bool background = false;
    // A resource picked in the resources palette. It isn't on the canvas, so nothing there
    // highlights and the canvas's Delete key leaves it alone; it only routes the inspector.
    QUuid resource;
    // A marker picked in the markers palette: like a resource, it only routes the inspector.
    QUuid marker;
    // A swimlane, by its heading.
    QUuid swimlane;

    bool isEmpty() const { return *this == Selection(); }
    bool contains(const QUuid &id) const { return items.contains(id); }
    bool operator==(const Selection &) const = default;

    static Selection ofItems(const QList<QUuid> &ids) { return Selection{ids, {}, false, {}, {}, {}}; }
    static Selection ofDependency(const QUuid &id) { return Selection{{}, id, false, {}, {}, {}}; }
    static Selection ofBackground() { return Selection{{}, {}, true, {}, {}, {}}; }
    static Selection ofResource(const QUuid &id) { return Selection{{}, {}, false, id, {}, {}}; }
    static Selection ofMarker(const QUuid &id) { return Selection{{}, {}, false, {}, id, {}}; }
    static Selection ofSwimlane(const QUuid &id) { return Selection{{}, {}, false, {}, {}, id}; }
};

// Owns one project (its tabs), their shared undo history, and the current selection.
//
// Everything that edits a chart edits the one on the tab in front, through apply(): the
// mutation runs on a copy, the result is normalised (summary rollups, dependency floors),
// and a snapshot of the whole project lands on the undo stack. Edits sharing a non-empty
// mergeKey on the same tab collapse into one undo step. Because a snapshot includes which
// tab was in front, undoing an edit brings back the tab it was made on, so nothing ever
// changes off-screen. Switching tabs isn't an undo step: it changes where the user is
// looking, not what the document says.
class Document : public QObject
{
    Q_OBJECT
public:
    explicit Document(ChartProject project, QObject *parent = nullptr);
    ~Document() override;

    const ChartProject &project() const { return m_project; }
    // The chart on the tab in front.
    const ChartModel &model() const { return m_project.activeChart(); }
    QUndoStack *undoStack() { return &m_undo; }

    bool apply(const QString &undoName, const std::function<void(ChartModel &)> &edit, const QString &mergeKey = {});
    // For edits to the tabs themselves: add, rename, duplicate, reorder, delete.
    bool applyProject(const QString &undoName, const std::function<void(ChartProject &)> &edit, const QString &mergeKey = {});

    void setActiveSheet(const QUuid &id);

    const Selection &selection() const { return m_selection; }
    void setSelection(const Selection &s);

    QString filePath() const { return m_filePath; }
    void setFilePath(const QString &path);
    bool isModified() const { return !m_undo.isClean() || m_changedOutsideUndo; }
    // Saved: clean again, including any change made outside the undo stack.
    void markSaved();

    // What a change to this document's file, made outside this window, calls for: nothing
    // (it's this window's own save, or says what the window already does), showing the file,
    // or, with unsaved edits here as well, asking the person which to keep.
    enum class ExternalChange { None, Reload, Conflict };
    ExternalChange externalChange(const ChartProject &disk) const;
    // Shows the file's version, as one undoable step, on the tab already in front if it still
    // exists. Leaves the document saved.
    void reload(const ChartProject &disk);
    // Records `disk` as what the file holds without showing it, so this window's own version
    // replaces it at the next save without asking again.
    void keepOver(const ChartProject &disk);

    // At a new day: each tab coloured by status re-evaluated for `today`, not as an undo
    // step. Marks the document edited only when a colour changed; returns whether one did.
    bool refreshForToday(const QDate &today);
    // Changes every state in the undo history, and the present one, without a step of its own:
    // for what a push recorded, which undoing mustn't take back. Leaves the document edited.
    void amendHistory(const std::function<void(ChartProject &)> &amend);
    bool isPristine() const; // untitled, unmodified, one empty tab

    // Used by the undo command only.
    void restore(const ChartProject &p);

signals:
    // Emitted before modelChanged when the tab in front changes, so a view can put away
    // what belongs to the previous tab (its scroll position) before redrawing.
    void activeSheetChanged(const QUuid &previous, const QUuid &current);
    void sheetsChanged();
    void modelChanged();
    void selectionChanged();
    void filePathChanged();

private:
    void pruneSelection();

    ChartProject m_project;
    QUndoStack m_undo;
    // A change made outside the undo stack (the midnight status pass) not yet saved.
    bool m_changedOutsideUndo = false;
    Selection m_selection;
    QString m_filePath;
    // The tabs as the file last held them, from this window's own reading or saving.
    ChartProject m_saved;
};
