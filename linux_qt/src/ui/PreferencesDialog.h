#pragma once

#include <QDialog>

class QComboBox;
class QLabel;
class QLineEdit;

// The assistant's settings (the Mac's AISettingsView): which backend answers, the model,
// the API key (kept in the desktop keyring), and where the Claude Code CLI is.
class PreferencesDialog : public QDialog
{
    Q_OBJECT
public:
    explicit PreferencesDialog(QWidget *parent = nullptr);

private:
    void updateState();
    void saveKey();
    void chooseCli();

    QComboBox *m_backend;
    QLineEdit *m_model;
    QLineEdit *m_apiKey;
    QLabel *m_keyStatus;
    QLineEdit *m_cliPath;
    QLabel *m_cliStatus;
};
