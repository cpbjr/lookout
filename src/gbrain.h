// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QJsonObject>
#include <QUrlQuery>
#include <QObject>
#include <QString>
#include <QVariantList>
#include <QVariantMap>

class GatewayClient;

// GBrain (HQ 2's GBrain page, electron/gbrain.ts): a bot's knowledge base, through the hermes-hq-gbrain add-on on
// the gateway. Recent pages, search by keyword, a page with its links, backlinks and history, the facts you saved,
// Save to GBrain from a message (Private, or Shared with agents on the same knowledge base), and whether the bot
// recalls it by itself. Reading never writes; a save is checked against the add-on's status first.
namespace GBrain {
inline const QString Plugin = QStringLiteral("hermes-hq-gbrain");
bool validSlug(const QString &slug);
bool validSource(const QString &id);
bool validFactId(const QString &id);
// The add-on's /status, in words: {installed (true, false or absent), ready, enabled, autoRecall, count, canSave,
// canCorrect, error}.
QVariantMap status(const QJsonObject &answer);
// Rows as the page lists them: {slug, sourceId, title, text, type, date}; bad slugs and sources dropped, 100 at most.
// For the bot (Ask GBrain's sources), nothing private or kept for some readers.
QVariantList pages(const QJsonValue &rows, bool bot = false);
// Facts: {id, text, title, type, sourceId, visibility, provenance, date}; for the bot, Shared facts only.
QVariantList facts(const QJsonValue &rows, bool bot = false);
// Ask GBrain's words in the draft, after what is there.
QString question(const QString &text, const QString &draft);
// A reply's link to a GBrain page, "#gbrain/<slug>?source_id=<source>": {slug, sourceId}, or empty. A reply can
// name a page but not another gateway, bot or route.
QVariantMap citation(const QString &href);
} // namespace GBrain

class GBrainPage : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool shown READ shown NOTIFY shownChanged)
    Q_PROPERTY(QString profile READ profile NOTIFY changed)
    Q_PROPERTY(bool loading READ loading NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    Q_PROPERTY(QVariantMap status READ status NOTIFY changed)
    Q_PROPERTY(QString scope READ scope NOTIFY changed)
    Q_PROPERTY(QString search READ search NOTIFY changed)
    Q_PROPERTY(QVariantList results READ results NOTIFY changed)
    Q_PROPERTY(QVariantList facts READ facts NOTIFY changed)
    Q_PROPERTY(QVariantMap page READ page NOTIFY changed)
    Q_PROPERTY(QString warning READ warning NOTIFY changed)
    Q_PROPERTY(QString notice READ notice NOTIFY changed)
    // Whether the current bot's GBrain is set up (Ask GBrain shows then), and what Find Sources found:
    // {question, loading, results, facts, warning, error}.
    Q_PROPERTY(bool available READ available NOTIFY changed)
    Q_PROPERTY(QVariantMap sources READ sources NOTIFY sourcesChanged)
    // A page opened from a reply's link: Back returns to the chat.
    Q_PROPERTY(bool fromChat READ fromChat NOTIFY changed)

public:
    explicit GBrainPage(GatewayClient *client, QObject *parent = nullptr);
    bool shown() const { return m_shown; }
    QString profile() const { return m_profile; }
    bool loading() const { return m_loading; }
    QString error() const { return m_error; }
    QVariantMap status() const { return m_status; }
    QString scope() const { return m_scope; }
    QString search() const { return m_search; }
    QVariantList results() const { return m_results; }
    QVariantList facts() const { return m_facts; }
    QVariantMap page() const { return m_page; }
    QString warning() const { return m_warning; }
    QString notice() const { return m_notice; }
    bool available() const { return m_status.value("ready").toBool(); }
    QVariantMap sources() const { return m_sources; }
    bool fromChat() const { return m_fromChat; }

    Q_INVOKABLE void show(const QString &profile);
    Q_INVOKABLE void hide();
    Q_INVOKABLE void refresh();
    // "pages" or "facts"; and the words to search for (empty: recent pages).
    Q_INVOKABLE void setScope(const QString &scope);
    Q_INVOKABLE void setSearch(const QString &words);
    Q_INVOKABLE void openPage(const QString &slug, const QString &sourceId);
    Q_INVOKABLE void closePage();
    Q_INVOKABLE void setAutoRecall(bool on);
    // Save to GBrain: the words, Private ("private") or Shared ("world"). Correct Fact replaces one's words.
    // From a message's menu: the bot's GBrain, without leaving the chat.
    Q_INVOKABLE void saveFact(const QString &profile, const QString &fact, const QString &visibility);
    Q_INVOKABLE void correctFact(const QVariantMap &original, const QString &fact);
    // The bot's GBrain status alone, for Ask GBrain and Save to GBrain while the page is closed.
    Q_INVOKABLE void prepare(const QString &profile);
    Q_INVOKABLE void findSources(const QString &question);
    Q_INVOKABLE QString questionFor(const QString &text, const QString &draft) const { return GBrain::question(text, draft); }
    Q_INVOKABLE bool isCitation(const QString &href) const { return !GBrain::citation(href).isEmpty(); }
    Q_INVOKABLE void openCitation(const QString &profile, const QString &href);
    Q_INVOKABLE void back();
    void reset();

signals:
    void shownChanged();
    void changed();
    void saved(bool ok, const QString &words);
    void sourcesChanged();

private:
    QString path(const QString &rest) const;
    QUrlQuery query() const;
    void read();
    void readStatus(bool andList);
    void setProfile(const QString &profile);
    void write(const QByteArray &verb, const QString &rest, const QJsonObject &body, const QString &done);
    void fail(int status, const QByteArray &body, int generation);

    GatewayClient *m_client;
    bool m_shown = false;
    bool m_loading = false;
    int m_generation = 0;
    QString m_profile;
    QString m_error;
    QVariantMap m_status;
    QString m_scope = QStringLiteral("pages");
    QString m_search;
    QVariantList m_results;
    QVariantList m_facts;
    QVariantMap m_page;
    QString m_warning;
    QString m_notice;
    QVariantMap m_sources;
    bool m_fromChat = false;
};
