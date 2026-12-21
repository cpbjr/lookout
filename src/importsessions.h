// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QDateTime>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QVariantList>

class GatewayClient;

// Import Sessions, under Settings (HQ's spec 3x-morepages §14): Claude Code and Codex conversations on the gateway's
// computer, brought into Hermes as chats. Pure parts first.
namespace ImportSessions {

struct Row {
    QString id; // an opaque handle, never a path
    QString source;
    QString label;
    QString title;
    QString cwd;
    double mtime = 0;
    int turns = 0;
    QString excerpt;
};

// The params of each call: the profile (left out for the default bot) and only the keys the gateway takes.
QJsonObject listParams(const QString &profile, const QString &source, int offset, int limit);
QJsonObject oneParams(const QString &profile, const QString &id);
Row fromJson(const QJsonObject &json);
// A next page added to what's loaded, with nothing twice.
QList<Row> merge(const QList<Row> &loaded, const QList<Row> &page);
// "project · 12 messages · 3 hours ago".
QString line(const Row &row, const QDateTime &now);
// Matches the loaded rows by title, label, folder or excerpt.
bool matches(const Row &row, const QString &query);

} // namespace ImportSessions

class ImportPage : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString profile READ profile NOTIFY changed)
    // "" for all, "claude" or "codex".
    Q_PROPERTY(QString source READ source NOTIFY changed)
    Q_PROPERTY(QString query READ query NOTIFY changed)
    Q_PROPERTY(bool loading READ loading NOTIFY changed)
    Q_PROPERTY(bool loaded READ loaded NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    // The gateway's Hermes is too old for this.
    Q_PROPERTY(bool unsupported READ unsupported NOTIFY changed)
    Q_PROPERTY(QString host READ host NOTIFY changed)
    Q_PROPERTY(int unreadable READ unreadable NOTIFY changed)
    Q_PROPERTY(bool more READ more NOTIFY changed)
    Q_PROPERTY(int total READ total NOTIFY changed)
    // [{id, title, line, excerpt}], the loaded rows the search keeps.
    Q_PROPERTY(QVariantList rows READ rows NOTIFY changed)
    // The conversation open: {id, title, messages: [{mine, text}], truncated, already, status: "loading" | "ok" | "failed"}.
    Q_PROPERTY(QVariantMap preview READ preview NOTIFY previewChanged)
    Q_PROPERTY(bool importing READ importing NOTIFY previewChanged)

public:
    explicit ImportPage(QObject *parent = nullptr) : QObject(parent) {}
    void setClient(GatewayClient *client) { m_client = client; }
    void setClock(std::function<QDateTime()> now) { m_now = std::move(now); }

    QString profile() const { return m_profile; }
    QString source() const { return m_source; }
    QString query() const { return m_query; }
    bool loading() const { return m_loading; }
    bool loaded() const { return m_loaded; }
    QString error() const { return m_error; }
    bool unsupported() const { return m_unsupported; }
    QString host() const { return m_host; }
    int unreadable() const { return m_unreadable; }
    bool more() const { return m_next >= 0; }
    int total() const { return int(m_rows.size()); }
    QVariantList rows() const;
    QVariantMap preview() const { return m_preview; }
    bool importing() const { return m_importing; }

    // From the top, for a bot ("" keeps the one chosen).
    Q_INVOKABLE void load(const QString &profile = {});
    Q_INVOKABLE void loadMore();
    Q_INVOKABLE void setSource(const QString &source);
    Q_INVOKABLE void setQuery(const QString &query);
    Q_INVOKABLE void openPreview(const QString &id);
    Q_INVOKABLE void closePreview();
    // Import the conversation open, or open the copy already in Hermes.
    Q_INVOKABLE void importOpen();

signals:
    void changed();
    void previewChanged();
    // The chat to open, imported or already there.
    void imported(const QString &profile, const QString &sessionId);
    void notice(const QString &text);

private:
    void fetch(int offset);

    QPointer<GatewayClient> m_client;
    std::function<QDateTime()> m_now = [] { return QDateTime::currentDateTime(); };
    QString m_profile = QStringLiteral("default");
    QString m_source;
    QString m_query;
    bool m_loading = false;
    bool m_loaded = false;
    QString m_error;
    bool m_unsupported = false;
    QString m_host;
    int m_unreadable = 0;
    int m_next = -1;
    int m_generation = 0;
    QList<ImportSessions::Row> m_rows;
    QVariantMap m_preview;
    int m_previewGeneration = 0;
    bool m_importing = false;
};
