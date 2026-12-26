#pragma once

#include <QString>

// Secrets in the desktop keyring (on Windows, Credential Manager), through QtKeychain when the
// build has it, or in the Mac's Keychain directly: the assistant's API key and trackers' tokens. Never in a settings file, and never in a chart.
namespace Keyring {

bool isAvailable();
// What the person calls it, to finish "saved in …".
QString place();
// Why there's nowhere to keep a secret, for a build without QtKeychain.
QString unavailable();
// Empty when there's none, or it couldn't be read.
QString read(const QString &account);
// Returns an error message, or empty on success. An empty secret removes it.
QString write(const QString &account, const QString &secret);

// Keeps secrets in memory for the rest of the run, so tests never touch the person's own.
void useMemoryForTests();

// A tracker's token belongs to its server (scheme, host, and port), and is only ever looked
// up by the server it's about to be sent to.
QString token(const QString &server);
QString setToken(const QString &server, const QString &token);

} // namespace Keyring
