#pragma once

#include <QKeySequence>
#include <QString>

// What the desktop the app is running on calls things.
namespace Platform {

#ifdef Q_OS_MACOS
inline constexpr bool kIsMac = true;
#else
inline constexpr bool kIsMac = false;
#endif

// The preferences window's name, as in "Add one in …".
inline QString settingsName() { return kIsMac ? QStringLiteral("Settings") : QStringLiteral("Preferences"); }

// A shortcut as the desktop writes it: "Ctrl+Z" is ⌘Z on a Mac.
inline QString keys(const char *portable)
{
    return QKeySequence(QString::fromLatin1(portable), QKeySequence::PortableText).toString(QKeySequence::NativeText);
}

} // namespace Platform
