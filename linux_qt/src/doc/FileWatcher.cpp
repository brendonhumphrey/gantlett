#include "FileWatcher.h"

#include <QFileInfo>

FileWatcher::FileWatcher(QObject *parent) : QObject(parent)
{
    m_settle.setSingleShot(true);
    m_settle.setInterval(kSettleMs);
    connect(&m_settle, &QTimer::timeout, this, [this] {
        attach();
        m_seen = stamp();
        // Gone for now: the folder says when it's back.
        if (m_seen.exists)
            emit changed();
    });
    connect(&m_watcher, &QFileSystemWatcher::fileChanged, this, [this] { m_settle.start(); });
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, [this] {
        attach();
        if (!(stamp() == m_seen))
            m_settle.start();
    });
}

FileWatcher::Stamp FileWatcher::stamp() const
{
    const QFileInfo info(m_path);
    return info.exists() ? Stamp{true, info.lastModified(), info.size()} : Stamp();
}

void FileWatcher::setPath(const QString &path)
{
    if (path == m_path)
        return;
    m_settle.stop();
    if (const QStringList watched = m_watcher.files() + m_watcher.directories(); !watched.isEmpty())
        m_watcher.removePaths(watched);
    m_path = path;
    m_seen = stamp();
    attach();
}

void FileWatcher::attach()
{
    if (m_path.isEmpty())
        return;
    const QFileInfo info(m_path);
    if (info.exists() && !m_watcher.files().contains(m_path))
        m_watcher.addPath(m_path);
    if (const QString folder = info.absolutePath(); QFileInfo::exists(folder) && !m_watcher.directories().contains(folder))
        m_watcher.addPath(folder);
}
