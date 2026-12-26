#pragma once

#include <QDateTime>
#include <QFileSystemWatcher>
#include <QObject>
#include <QTimer>

// Tells a window when its file changes on disk, whoever changed it: gantlett-mcp, a sync
// service, a `git checkout`, or the window's own save (which Document::externalChange then
// recognises and ignores). The counterpart of the Mac's FileChangeMonitor.
//
// A safe save writes a new file and renames it over the old one, which ends a watch on the
// file itself, so the folder is watched too, and the file again once it's back. A burst of
// events is reported once, after it settles.
class FileWatcher : public QObject
{
    Q_OBJECT
public:
    explicit FileWatcher(QObject *parent = nullptr);

    // An empty path watches nothing.
    void setPath(const QString &path);

    // How long the file has to stay quiet before a change is reported.
    static constexpr int kSettleMs = 250;

signals:
    void changed();

private:
    struct Stamp {
        bool exists = false;
        QDateTime modified;
        qint64 size = 0;
        bool operator==(const Stamp &) const = default;
    };
    Stamp stamp() const;
    void attach();

    QString m_path;
    Stamp m_seen; // so other files changing in the folder aren't taken for this one
    QFileSystemWatcher m_watcher;
    QTimer m_settle;
};
