// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "palette.h"

#include <QRegularExpression>
#include <algorithm>

namespace Palette {

QString fold(const QString &text) {
    const QString decomposed = text.normalized(QString::NormalizationForm_KD);
    QString out;
    out.reserve(decomposed.size());
    for (const QChar c : decomposed)
        if (c.category() != QChar::Mark_NonSpacing)
            out += c.toLower();
    return out;
}

namespace {
const QStringList order{QStringLiteral("goto"), QStringLiteral("bots"), QStringLiteral("sessions"),
                        QStringLiteral("settings"), QStringLiteral("actions")};

QStringList words(const QString &text) {
    return fold(text).split(QRegularExpression(QStringLiteral("[^\\w]+")), Qt::SkipEmptyParts);
}
} // namespace

int score(const Entry &entry, const QString &query) {
    const QStringList typed = words(query);
    if (typed.isEmpty())
        return 0;
    const QString title = fold(entry.title);
    QStringList hay = words(entry.title);
    for (const QString &keyword : entry.keywords)
        hay += words(keyword);
    for (const QString &word : typed) {
        const bool found = title.contains(word)
                           || std::any_of(hay.cbegin(), hay.cend(), [&](const QString &h) { return h.startsWith(word); });
        if (!found)
            return 0;
    }
    const QString whole = typed.join(u' ');
    if (title.startsWith(whole))
        return 3;
    const QStringList titleWords = words(entry.title);
    if (std::any_of(titleWords.cbegin(), titleWords.cend(), [&](const QString &w) { return w.startsWith(typed.first()); }))
        return 2;
    return 1;
}

QList<Entry> results(const QList<Entry> &entries, const QString &query, int perGroup, int *more) {
    if (more)
        *more = 0;
    QList<Entry> out;
    for (const QString &group : order) {
        QList<QPair<int, int>> hits; // score, index: the source's order breaks ties
        for (int i = 0; i < entries.size(); ++i) {
            if (entries.at(i).group != group)
                continue;
            const int s = score(entries.at(i), query);
            if (s > 0)
                hits.append({s, i});
        }
        std::stable_sort(hits.begin(), hits.end(), [](const auto &a, const auto &b) { return a.first > b.first; });
        if (group == QLatin1String("sessions") && more)
            *more = std::max(0, int(hits.size()) - perGroup);
        for (int i = 0; i < hits.size() && i < perGroup; ++i)
            out.append(entries.at(hits.at(i).second));
    }
    return out;
}

QString groupTitle(const QString &group) {
    if (group == QLatin1String("goto"))
        return QObject::tr("Go To");
    if (group == QLatin1String("bots"))
        return QObject::tr("Bots");
    if (group == QLatin1String("sessions"))
        return QObject::tr("Chats");
    if (group == QLatin1String("settings"))
        return QObject::tr("Settings");
    return QObject::tr("Actions");
}

} // namespace Palette

void PalettePage::setQuery(const QString &query) {
    m_query = query;
    m_results.clear();
    m_more = 0;
    if (!query.trimmed().isEmpty() && m_source) {
        QString group;
        for (const Palette::Entry &e : Palette::results(m_source(), query, 6, &m_more)) {
            m_results.append(QVariantMap{{"group", e.group}, {"groupTitle", Palette::groupTitle(e.group)}, {"first", e.group != group},
                                         {"kind", e.kind}, {"id", e.id}, {"profile", e.profile}, {"title", e.title},
                                         {"detail", e.detail}, {"glyph", e.glyph}});
            group = e.group;
        }
    }
    emit changed();
}
