// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QObject>
#include <QSet>
#include <QTimer>
#include <functional>

class GatewayClient;

// What you set follows you between devices, as HQ's GatewaySync does: each synced thing is one document on the
// gateway, `ui_meta["hermes-hq-sync.<name>"]` on the default bot's profile, so HQ on a phone or a Mac and Lookout
// signed in to the same gateway read the same one. The envelope is {"v": 1, "at": <ms>, "by": "<device>", "data": …}.
// A roster that arrives brings another device's copy in; a change here is written 600 ms later, after reading the
// roster again and taking in what another device wrote meanwhile, with compare-and-swap where the gateway has it.
class GatewaySync : public QObject {
    Q_OBJECT

public:
    // How a copy from the gateway meets this device's: it replaces it, both are kept the first time two devices meet,
    // or this device's change is kept on top of another device's newer copy.
    enum class Merge { Replace, FirstContact, Rebase };
    struct Document {
        QString name;
        std::function<QJsonValue()> value;
        // `base` is the copy both last agreed on (null before the first sync).
        std::function<void(const QJsonValue &data, Merge merge, const QJsonValue &base)> adopt;
        // True for a value with nothing of this device's in it, which a device that never synced doesn't write
        // (empty lists and objects all the way down, when not given).
        std::function<bool(const QJsonValue &)> blank = {};
    };

    explicit GatewaySync(GatewayClient *client, QObject *parent = nullptr);

    void add(const Document &document);
    // A document may have changed: written only when its value differs from the last one known.
    void changed(const QString &name);
    // A profiles.list answer: another device's copies come in, and what waits here goes.
    void pulled(const QJsonObject &profilesList);
    // The gateway in use; each keeps what was last agreed for each document.
    void setScope(const QString &gateway);
    QJsonObject saved() const { return m_saved; }
    void setSaved(const QJsonObject &saved);
    void setDelay(int ms) { m_timer.setInterval(ms); }
    // Reads the roster for another device's changes now; it is also read every minute while connected.
    void pullNow();
    void setDeviceName(const QString &name) { m_device = name; }
    bool pending(const QString &name) const;
    static QString key(const QString &name) { return QStringLiteral("hermes-hq-sync.") + name; }

    // A three-way merge of two lists of objects by "id": the other device's order, less what this one dropped since
    // `base`, with what this one added first and this one's version of an item it changed.
    static QJsonArray merged(const QJsonArray &remote, const QJsonArray &local, const QJsonArray &base);

signals:
    void settingsChanged();
    void written(const QString &name);

private:
    struct State {
        double base = 0;
        bool pending = false;
        QJsonValue known;
    };
    State state(const QString &name) const;
    void save(const QString &name, const State &state);
    void adopt(const Document &document, const QJsonObject &envelope, Merge merge);
    void flush();
    void arm(int ms);
    static QJsonObject defaultRow(const QJsonObject &list);

    GatewayClient *m_client = nullptr;
    QList<Document> m_documents;
    QString m_scope;
    QJsonObject m_saved;
    QHash<QString, QJsonValue> m_lastRaw;
    QSet<QString> m_adopting;
    QTimer m_timer;
    QTimer m_poll;
    bool m_flushing = false;
    bool m_cantWrite = false;
    int m_failures = 0;
    QString m_device = QStringLiteral("Linux");
};
