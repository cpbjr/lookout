// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QObject>

// Whether the Settings page shows in the chat's place (HQ's spec 1x-settings §3). What it shows and writes is the
// backend's: the gateway, the bots, and their names.
class SettingsPage : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool shown READ shown NOTIFY shownChanged)

public:
    using QObject::QObject;
    bool shown() const { return m_shown; }
    Q_INVOKABLE void show() {
        if (m_shown)
            return;
        m_shown = true;
        emit shownChanged();
    }
    Q_INVOKABLE void hide() {
        if (!m_shown)
            return;
        m_shown = false;
        emit shownChanged();
    }

signals:
    void shownChanged();

private:
    bool m_shown = false;
};
