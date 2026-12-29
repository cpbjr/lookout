// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QObject>

// Whether the Settings page shows in the chat's place (HQ's spec 1x-settings §3). What it shows and writes is the
// backend's: the gateway, the bots, and their names.
class SettingsPage : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool shown READ shown NOTIFY shownChanged)
    // A page within Settings: "" for Settings itself, "diagnostics", "status", "usage", "spawn", "webhooks", "messaging", "starmap", "import", "files" or "review".
    Q_PROPERTY(QString section READ section NOTIFY sectionChanged)
    // Files or Changes opened from a chat's menu: Back returns to the chat instead of Settings.
    Q_PROPERTY(bool fromChat READ fromChat NOTIFY fromChatChanged)

public:
    using QObject::QObject;
    bool shown() const { return m_shown; }
    QString section() const { return m_section; }
    bool fromChat() const { return m_fromChat; }
    bool diagnosticsShown() const { return m_shown && m_section == QLatin1String("diagnostics"); }
    Q_INVOKABLE void showDiagnostics() {
        clearFromChat();
        show();
        setSection(QStringLiteral("diagnostics"));
    }
    // Diagnostics, Status & Maintenance ("status") or Usage.
    Q_INVOKABLE void open(const QString &section) {
        clearFromChat();
        show();
        setSection(section);
    }
    // Files ("files") or Changes ("review") opened from a chat's menu.
    Q_INVOKABLE void openFromChat(const QString &section) {
        if (!m_fromChat) {
            m_fromChat = true;
            emit fromChatChanged();
        }
        show();
        setSection(section);
    }
    Q_INVOKABLE void back() {
        clearFromChat();
        setSection({});
    }
    // Settings, with New Bot open (from Ctrl+K).
    Q_INVOKABLE void askNewBot() {
        clearFromChat();
        show();
        setSection({});
        emit newBotAsked();
    }
    Q_INVOKABLE void show() {
        if (m_shown)
            return;
        m_shown = true;
        emit shownChanged();
    }
    Q_INVOKABLE void hide() {
        if (!m_shown && !m_fromChat)
            return;
        const bool wasShown = m_shown;
        m_shown = false;
        clearFromChat();
        setSection({});
        if (wasShown)
            emit shownChanged();
    }

signals:
    void shownChanged();
    void fromChatChanged();
    void newBotAsked();
    void sectionChanged();

private:
    void clearFromChat() {
        if (!m_fromChat)
            return;
        m_fromChat = false;
        emit fromChatChanged();
    }
    void setSection(const QString &section) {
        if (m_section == section)
            return;
        m_section = section;
        emit sectionChanged();
    }

    bool m_shown = false;
    bool m_fromChat = false;
    QString m_section;
};
