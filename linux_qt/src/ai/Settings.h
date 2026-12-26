#pragma once

#include <QString>

// The assistant's settings (the Mac's AISettings): which backend answers, the model, and
// where the Claude Code CLI lives, in QSettings; the API key in the desktop keyring, never
// in a settings file. Read fresh for every turn, so a change applies to the next message.
namespace AI::Settings {

enum class BackendKind { ApiKey, ClaudeCli };

QString displayName(BackendKind kind);

BackendKind backendKind();
void setBackendKind(BackendKind kind);
// Model ids churn: a starting point the user can edit, not a guarantee.
inline const QString kDefaultModelID = QStringLiteral("claude-sonnet-5");
QString modelID();
void setModelID(const QString &id);
QString cliPathOverride();
void setCliPathOverride(const QString &path);
bool chatExpanded();
void setChatExpanded(bool expanded);

// The person's agreement to their charts being sent to Anthropic, which both backends do
// (the Mac's AIDataConsent): asked before the first message, and withdrawn in Preferences.
bool consentGiven();
void setConsentGiven(bool given);
inline const QString kConsentTitle = QStringLiteral("Send this chart to Anthropic?");
inline const QString kConsentMessage = QStringLiteral(
    "To answer, the assistant sends Anthropic, the maker of Claude, what you type, any picture you attach, and the chart's "
    "contents: every tab's items, names, dates, notes, resources, and markers (and, with a codebase attached, the files it "
    "reads). Anthropic handles it under its own terms and privacy policy, those of your API key or Claude account. Nothing "
    "is sent until you allow it, and you can withdraw this in Preferences.");

// The desktop keyring, through QtKeychain when the build has it.
bool keyringAvailable();
QString apiKey();
// Returns an error message, or empty on success. An empty key removes it.
QString setApiKey(const QString &key);

// Finds a usable `claude`: the override, then the usual install locations, then a login
// shell's PATH, since a desktop launcher hands the app a minimal one. Empty if none.
QString locateCli(const QString &override = cliPathOverride());
// Runs `<path> --version` before an override is saved.
bool selfTestCli(const QString &path);

} // namespace AI::Settings
