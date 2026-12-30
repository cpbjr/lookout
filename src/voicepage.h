// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QVariantList>

class GatewayClient;

// Settings › Voice (HQ's spec 3x-talk, §9): the bot's speech to text and text to speech on its gateway, read with
// GET /api/config and saved a moment after each change with PUT /api/config, which the gateway merges into what it has.
// Lookout's own switches (Read Replies Aloud, Send Memo on Release) sit beside them and are kept here.
class VoicePage : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString profile READ profile NOTIFY changed)
    Q_PROPERTY(bool loaded READ loaded NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    Q_PROPERTY(bool saving READ saving NOTIFY changed)
    Q_PROPERTY(QString saveError READ saveError NOTIFY changed)
    // [{key, label, kind: "switch"|"choice"|"text"|"number", value, description, options: [{value, label}], min, max}]
    Q_PROPERTY(QVariantList transcription READ transcription NOTIFY changed)
    Q_PROPERTY(QVariantList speech READ speech NOTIFY changed)
    // voice.auto_tts, the last row of Text to Speech.
    Q_PROPERTY(QVariantMap messagingReplies READ messagingReplies NOTIFY changed)

public:
    explicit VoicePage(QObject *parent = nullptr);
    void setClient(GatewayClient *client) { m_client = client; }

    void load(const QString &profile);
    QString profile() const { return m_profile; }
    bool loaded() const { return m_loaded; }
    QString error() const { return m_error; }
    bool saving() const { return m_saving || m_patchTimer.isActive(); }
    QString saveError() const { return m_saveError; }
    QVariantList transcription() const;
    QVariantList speech() const;
    QVariantMap messagingReplies() const;

    Q_INVOKABLE void set(const QString &key, const QVariant &value);
    Q_INVOKABLE void retry();

    // A dotted key's value in a config, or undefined.
    static QJsonValue valueAt(const QJsonObject &config, const QString &key);
    static void insertAt(QJsonObject &config, const QString &key, const QJsonValue &value);
    // Keys a settings page never shows (spec §9.2): wake words, stop words, and the live engines' own.
    static bool hidden(const QString &key);

signals:
    void changed();
    // The gateway took a change: anything that read its voice settings reads them again.
    void saved();

private:
    QVariantMap field(const QString &key, const QString &label, const QString &kind, const QString &description = {},
                      const QList<QPair<QString, QString>> &options = {}) const;
    void flush();

    QPointer<GatewayClient> m_client;
    QString m_profile;
    bool m_loaded = false;
    QString m_error;
    bool m_saving = false;
    QString m_saveError;
    QJsonObject m_config;
    QJsonObject m_patch;   // waiting to be saved
    QJsonObject m_failed;  // the last patch that didn't save, for Retry
    QTimer m_patchTimer;
    int m_generation = 0;
};
