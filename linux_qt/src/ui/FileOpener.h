#pragma once

#include <QObject>

// Opens the charts macOS hands the app, from Finder, the Dock, or `open`. It sends them as
// events rather than arguments, whether or not the app was already running. Nothing sends one
// on Linux or Windows, where they come as arguments.
class FileOpener : public QObject
{
public:
    using QObject::QObject;

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
};
