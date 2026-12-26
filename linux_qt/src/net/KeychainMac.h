#pragma once

#include <QString>

// Passwords in the Mac's Keychain, for Keyring.
namespace KeychainMac {

// Empty when there's none, or it couldn't be read.
QString read(const QString &service, const QString &account);
// Returns an error message, or empty on success. An empty secret removes it.
QString write(const QString &service, const QString &account, const QString &secret);

} // namespace KeychainMac
