// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QObject>
#include <QStringList>
#include <QVariantList>
#include <functional>

// Ctrl+K: search chats, pages, bots, settings and actions in one place (HQ's More search, spec 3x-morepages §18, and
// the web's command palette). Pure parts first.
namespace Palette {

struct Entry {
    QString group;    // "goto", "bots", "sessions", "settings" or "actions"
    QString kind;     // what pressing it does: "page", "settings", "bot", "session", "action"
    QString id;       // the page, section, profile, chat or action
    QString profile;  // a chat's bot
    QString title;
    QString detail;   // the small words beside it: "Settings", the chat's bot and time, "Hermes 1.2.3"
    QString glyph;
    QStringList keywords;
};

// Lower case, with accents taken off, so "Cafe" finds "Café".
QString fold(const QString &text);
// 0 when it doesn't match; otherwise 3 for a title that starts with the query, 2 for a word of the title that does,
// 1 for anything else that matches. Every typed word has to be found in the title or a keyword.
int score(const Entry &entry, const QString &query);
// The matches, grouped in HQ's order (Go To, Bots, Sessions, Settings, Actions), best first within a group, at most
// `perGroup` in each; `more` gets how many sessions were left out.
QList<Entry> results(const QList<Entry> &entries, const QString &query, int perGroup = 6, int *more = nullptr);
// "Go To", "Bots", …
QString groupTitle(const QString &group);

} // namespace Palette

class PalettePage : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString query READ query NOTIFY changed)
    // [{group, groupTitle, first, kind, id, profile, title, detail, glyph}]
    Q_PROPERTY(QVariantList results READ results NOTIFY changed)
    Q_PROPERTY(int count READ count NOTIFY changed)
    // Sessions that matched beyond the ones shown.
    Q_PROPERTY(int moreSessions READ moreSessions NOTIFY changed)

public:
    using QObject::QObject;
    // Where the entries come from: what the gateway has now, read on each change of the query.
    void setSource(std::function<QList<Palette::Entry>()> source) { m_source = std::move(source); }
    QString query() const { return m_query; }
    QVariantList results() const { return m_results; }
    int count() const { return int(m_results.size()); }
    int moreSessions() const { return m_more; }
    Q_INVOKABLE void setQuery(const QString &query);
    Q_INVOKABLE void refresh() { setQuery(m_query); }

signals:
    void changed();

private:
    std::function<QList<Palette::Entry>()> m_source;
    QString m_query;
    QVariantList m_results;
    int m_more = 0;
};
