// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "sessions.h"

#include <QCoreApplication>
#include <QJsonDocument>
#include <QLocale>
#include <QUrl>
#include <QUrlQuery>
#include <QRegularExpression>
#include <QSet>
#include <algorithm>
#include <cmath>
#include <limits>

#include "find.h"

namespace Sessions {

namespace {

double number(const QJsonValue &value) {
    const double out = value.toDouble(-1);
    return out > 0 && qIsFinite(out) ? out : 0;
}
} // namespace

namespace ChatColors {
struct Words {
    Q_DECLARE_TR_FUNCTIONS(ChatColors)
};
QStringList names() {
    return {Words::tr("Red"), Words::tr("Orange"), Words::tr("Yellow"), Words::tr("Lime"), Words::tr("Green"), Words::tr("Mint"),
            Words::tr("Teal"), Words::tr("Sky"), Words::tr("Blue"), Words::tr("Purple"), Words::tr("Magenta"), Words::tr("Pink")};
}

QString css(int index) {
    if (index < 0 || index >= Count)
        return {};
    // HQ's hslRgb: hue index × 30°, saturation 68%, lightness 58%.
    const double h = (index * 30) % 360, s = 0.68, l = 0.58, a = s * std::min(l, 1 - l);
    const auto f = [&](double n) {
        const double k = std::fmod(n + h / 30, 12);
        return l - a * std::max(-1.0, std::min({k - 3, 9 - k, 1.0}));
    };
    const auto byte = [](double v) { return QStringLiteral("%1").arg(int(std::lround(v * 255)), 2, 16, QLatin1Char('0')); };
    return u'#' + byte(f(0)) + byte(f(8)) + byte(f(4));
}
} // namespace ChatColors

Row fromJson(const QJsonObject &json, const QString &profile) {
    Row row;
    row.id = json.value("id").toString(json.value("session_id").toString()).trimmed();
    row.profile = json.value("profile").toString(profile).trimmed();
    if (row.profile.isEmpty())
        row.profile = profile.isEmpty() ? QStringLiteral("default") : profile;
    row.title = json.value("title").toString();
    row.preview = json.value("preview").toString(json.value("first_message").toString());
    row.source = json.value("source").toString();
    row.snippet = json.value("snippet").toString();
    row.cwd = json.value("cwd").toString().trimmed();
    row.projectId = json.value("project_id").toString().trimmed();
    row.lineageRoot = json.value("_lineage_root_id").toString().trimmed();
    row.lastActive = number(json.value("last_active"));
    row.started = number(json.value("started_at"));
    if (row.started == 0)
        row.started = number(json.value("session_started"));
    if (row.lastActive == 0)
        row.lastActive = row.started;
    row.messageCount = qMax(0, json.value("message_count").toInt());
    row.pinned = json.value("pinned").toBool();
    row.archived = json.value("archived").toBool();
    row.unread = json.value("unread").toBool();
    row.hidden = json.value("hidden").toBool();
    return row;
}

QList<Row> fromList(const QJsonObject &answer) {
    const QJsonValue recents = answer.value("recents");
    const QJsonArray sessions = recents.isObject() ? recents.toObject().value("sessions").toArray()
                                                   : answer.value("sessions").toArray();
    QList<Row> rows;
    QSet<QString> seen;
    for (const QJsonValue &value : sessions) {
        const Row row = fromJson(value.toObject());
        // A bot's own chat is hidden on the gateway, so never listed; one that slips through stays out too.
        if (row.id.isEmpty() || row.hidden || row.archived || isHiddenHit(row) || seen.contains(row.profile + '\n' + row.id))
            continue;
        seen.insert(row.profile + '\n' + row.id);
        rows.append(row);
    }
    return rows;
}

QString titleOf(const Row &row) {
    if (!row.title.trimmed().isEmpty())
        return row.title.trimmed();
    if (!row.preview.trimmed().isEmpty())
        return row.preview.simplified();
    return QObject::tr("Untitled session");
}

QString groupOf(double lastActive, const QDateTime &now) {
    if (lastActive <= 0)
        return QObject::tr("Older");
    const QDate day = QDateTime::fromMSecsSinceEpoch(qint64(lastActive * 1000)).toLocalTime().date();
    const qint64 back = day.daysTo(now.toLocalTime().date());
    if (back <= 0)
        return QObject::tr("Today");
    if (back == 1)
        return QObject::tr("Yesterday");
    if (back < 7)
        return QObject::tr("Previous 7 Days");
    if (back < 30)
        return QObject::tr("Previous 30 Days");
    return QObject::tr("Older");
}

QString timeLabel(double lastActive, const QDateTime &now) {
    if (lastActive <= 0)
        return {};
    const QDateTime when = QDateTime::fromMSecsSinceEpoch(qint64(lastActive * 1000)).toLocalTime();
    const qint64 back = when.date().daysTo(now.toLocalTime().date());
    const QLocale locale;
    if (back <= 0)
        return locale.toString(when.time(), QLocale::ShortFormat);
    if (back == 1)
        return QObject::tr("Yesterday");
    if (back < 7)
        return locale.dayName(when.date().dayOfWeek(), QLocale::ShortFormat);
    return locale.toString(when.date(), QLocale::ShortFormat);
}

QList<Row> matching(const QList<Row> &rows, const QString &query, const QHash<QString, QString> &botNames) {
    const QStringList words = query.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
    if (words.isEmpty())
        return {};
    QList<Row> out;
    for (const Row &row : rows) {
        const QString hay = titleOf(row) + QLatin1Char('\n') + row.preview + QLatin1Char('\n') + botNames.value(row.profile, row.profile);
        if (std::all_of(words.cbegin(), words.cend(), [&hay](const QString &word) { return !Find::ranges(word, hay).isEmpty(); }))
            out.append(row);
    }
    return out;
}

QList<Row> merge(const QList<QList<Row>> &lists) {
    QList<Row> out;
    QSet<QString> seen;
    for (qsizetype rank = 0;; ++rank) {
        bool any = false;
        for (const QList<Row> &list : lists) {
            if (rank >= list.size())
                continue;
            any = true;
            const Row &row = list.at(rank);
            const QString key = row.profile + '\n' + row.id;
            if (!seen.contains(key)) {
                seen.insert(key);
                out.append(row);
            }
        }
        if (!any)
            return out;
    }
}

bool isHiddenHit(const Row &row) {
    const QString title = row.title.trimmed();
    return row.hidden || title == QLatin1String("Bot Chat") || title == QLatin1String("Agent Inbox") || title.startsWith(QLatin1String("Group: "));
}

QString cleanSnippet(const QString &snippet, int around) {
    QString text = snippet;
    // Tool output comes as JSON, line-numbered files and Markdown; the row wants the words.
    text.replace(QRegularExpression(QStringLiteral("\\[([^\\]]*)\\]\\([^)]*\\)")), QStringLiteral("\\1"));
    text.replace(QRegularExpression(QStringLiteral("(?m)^\\s*\\d+\\|")), QString());
    text.replace(QRegularExpression(QStringLiteral("[{}\\[\\]\"]")), QStringLiteral(" "));
    text.replace(QRegularExpression(QStringLiteral("[*_`#]+")), QString());
    text = text.simplified();
    const int mark = text.indexOf(QLatin1String(">>>"));
    if (mark > around / 3) {
        // Open a little before the match, at a word.
        int from = text.lastIndexOf(QLatin1Char(' '), mark - around / 3);
        from = from < 0 ? mark - around / 3 : from + 1;
        text = QStringLiteral("…") + text.mid(from);
    }
    if (text.size() > around + 6) {
        int to = text.indexOf(QLatin1Char(' '), around);
        const int close = text.indexOf(QLatin1String("<<<"));
        if (to < 0 || to < close)
            to = qMax(close + 3, around);
        if (to < text.size())
            text = text.left(to) + QStringLiteral("…");
    }
    return text;
}

} // namespace Sessions

QVariant SessionModel::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() >= m_rows.size())
        return {};
    const Sessions::Row &row = m_rows.at(index.row());
    const QString owner = m_botNames.value(row.profile, row.profile);
    switch (role) {
    case IdRole: return row.more ? QString() : row.id;
    case ProfileRole: return row.profile;
    case TitleRole: return !row.more ? Sessions::titleOf(row) : row.moreCount > 0 ? QObject::tr("Show %n more", nullptr, row.moreCount) : QObject::tr("Show less");
    case LineRole: {
        if (row.more)
            return {};
        // The bot's name, then the match in what was said, or the chat's first words.
        const QString more = row.hit ? Sessions::cleanSnippet(row.snippet)
                                     : (!row.title.trimmed().isEmpty() ? row.preview.simplified() : QString());
        return more.isEmpty() ? owner : owner + QStringLiteral(" · ") + more;
    }
    case TimeRole: return row.more ? QString() : Sessions::timeLabel(row.lastActive, m_now);
    case SectionRole: return m_sections.value(index.row());
    case UnreadRole: return row.unread;
    case PinnedRole: return row.pinned;
    case PrRole: return row.pr;
    case PrWordsRole: return row.prWords;
    case ColorRole: return Sessions::ChatColors::css(row.color);
    case ColorIndexRole: return row.color;
    case CurrentRole: return !row.more && row.id == m_current;
    case HitRole: return row.hit;
    case ArchivedRole: return row.archived;
    case MoreRole: return row.more;
    case MoreCountRole: return row.moreCount;
    }
    return {};
}

QHash<int, QByteArray> SessionModel::roleNames() const {
    return {{IdRole, "sessionId"}, {ProfileRole, "profile"}, {TitleRole, "title"}, {LineRole, "line"}, {TimeRole, "time"},
            {SectionRole, "section"}, {UnreadRole, "unread"}, {PinnedRole, "pinned"}, {CurrentRole, "current"},
            {PrRole, "pr"}, {PrWordsRole, "prWords"}, {ColorRole, "color"}, {ColorIndexRole, "colorIndex"},
            {HitRole, "hit"}, {ArchivedRole, "archived"}, {MoreRole, "more"}, {MoreCountRole, "moreCount"}};
}

void SessionModel::set(const QList<Sessions::Row> &rows, const QHash<QString, QString> &botNames, const QString &current,
                       const QDateTime &now, const QHash<QString, QString> &groupOf, const QStringList &groupOrder,
                       bool flat, const QSet<QString> &expandedGroups, int groupLimit) {
    beginResetModel();
    m_now = now;
    m_botNames = botNames;
    m_current = current;
    QList<Sessions::Row> pinned, dated, archived, hits;
    for (const Sessions::Row &row : rows)
        (row.hit ? hits : row.archived ? archived : row.pinned ? pinned : dated).append(row);
    const auto chatKey = [](const Sessions::Row &row) { return row.profile + QLatin1Char('\n') + row.id; };
    const auto newest = [this, chatKey](const Sessions::Row &a, const Sessions::Row &b) {
        if (m_sort == Sort::Status) {
            const int x = m_rank.value(chatKey(a), 99), y = m_rank.value(chatKey(b), 99);
            if (x != y)
                return x < y;
        }
        if (m_sort == Sort::Created && a.started != b.started)
            return a.started > b.started;
        return a.lastActive > b.lastActive;
    };
    std::stable_sort(pinned.begin(), pinned.end(), newest);
    if (!groupOf.isEmpty()) {
        // One run per project, in the order the groups hold their newest chat; chats in the same group newest first.
        const auto rank = [&](const Sessions::Row &row) {
            const int at = groupOrder.indexOf(groupOf.value(chatKey(row)));
            return at < 0 ? groupOrder.size() : at;
        };
        std::stable_sort(dated.begin(), dated.end(), [&](const Sessions::Row &a, const Sessions::Row &b) {
            const int x = rank(a), y = rank(b);
            if (x != y)
                return x < y;
            return newest(a, b);
        });
    } else {
        std::stable_sort(dated.begin(), dated.end(), newest);
    }
    if (!groupOf.isEmpty() && groupLimit > 0) {
        // Each project's group shows its first few chats, then "Show N more" for the rest; opened, it shows every chat
        // and "Show less" under them, as HQ's SessionShowMoreRow does.
        QHash<QString, int> total;
        for (const Sessions::Row &row : std::as_const(dated))
            ++total[groupOf.value(chatKey(row), QObject::tr("Home"))];
        QList<Sessions::Row> capped;
        QHash<QString, int> shown;
        for (const Sessions::Row &row : std::as_const(dated)) {
            const QString label = groupOf.value(chatKey(row), QObject::tr("Home"));
            const bool open = expandedGroups.contains(label);
            const int at = shown.value(label) + 1;
            if (!open && at > groupLimit)
                continue;
            capped.append(row);
            shown[label] = at;
            const int all = total.value(label);
            if (all > groupLimit && at == (open ? all : groupLimit)) {
                Sessions::Row more;
                more.more = true;
                more.moreGroup = label;
                more.moreCount = open ? 0 : all - groupLimit;
                capped.append(more);
            }
        }
        dated = capped;
    }
    std::stable_sort(archived.begin(), archived.end(), newest);
    if (m_chatOrder) {
        // Manual lays each group's chats out in your order, a group at a time, so the date headings stay in time order
        // and a chat stays in its project (HQ's SessionManualOrder).
        const auto groupKey = [&](const Sessions::Row &row) {
            return row.more ? QStringLiteral("\n") + row.moreGroup
                 : !groupOf.isEmpty() ? groupOf.value(chatKey(row), QObject::tr("Home"))
                 : flat ? QString() : Sessions::groupOf(row.lastActive, now);
        };
        const auto arrange = [&](const QList<Sessions::Row> &list, bool grouped) {
            QList<Sessions::Row> out;
            for (qsizetype start = 0; start < list.size();) {
                qsizetype end = start + 1;
                if (grouped)
                    while (end < list.size() && !list.at(end).more && groupKey(list.at(end)) == groupKey(list.at(start)))
                        ++end;
                else
                    end = list.size();
                if (list.at(start).more) {
                    out.append(list.at(start));
                    start = end;
                    continue;
                }
                QStringList keys;
                QHash<QString, Sessions::Row> byKey;
                for (qsizetype i = start; i < end; ++i) {
                    keys << orderKey(list.at(i));
                    byKey.insert(keys.last(), list.at(i));
                }
                for (const QString &key : BotOrder::ordered(keys, *m_chatOrder))
                    out.append(byKey.value(key));
                start = end;
            }
            return out;
        };
        pinned = arrange(pinned, false);
        dated = arrange(dated, true);
        archived = arrange(archived, false);
    }
    m_rows = pinned + dated + archived + hits;
    m_sections.clear();
    for (const Sessions::Row &row : std::as_const(m_rows))
        m_sections.append(row.hit ? QObject::tr("In What Was Said")
                          : row.more ? row.moreGroup
                          : row.archived ? QObject::tr("Archived")
                          : row.pinned ? QObject::tr("Pinned")
                          : !groupOf.isEmpty() ? groupOf.value(chatKey(row), QObject::tr("Home"))
                          : flat ? QString()
                                 : Sessions::groupOf(row.lastActive, now));
    endResetModel();
    emit countChanged();
}

QStringList SessionModel::drawnOrder() const {
    QStringList out;
    for (const Sessions::Row &row : m_rows)
        if (!row.more && !row.hit)
            out << orderKey(row);
    return out;
}

QVariantList SessionModel::rowMoves(const QString &profile, const QString &id) const {
    QVariantList out;
    if (!m_chatOrder)
        return out;
    for (qsizetype i = 0; i < m_rows.size(); ++i) {
        const Sessions::Row &row = m_rows.at(i);
        if (row.more || row.hit || row.id != id || row.profile != profile)
            continue;
        const auto sameGroup = [&](qsizetype j) {
            return j >= 0 && j < m_rows.size() && !m_rows.at(j).more && !m_rows.at(j).hit && m_sections.value(j) == m_sections.value(i);
        };
        if (sameGroup(i - 1))
            out << -1;
        if (sameGroup(i + 1))
            out << 1;
        break;
    }
    return out;
}

void SessionModel::moveRow(const QString &profile, const QString &id, int delta) {
    if (!m_chatOrder || !rowMoves(profile, id).contains(delta))
        return;
    qsizetype at = -1;
    for (qsizetype i = 0; i < m_rows.size() && at < 0; ++i)
        if (!m_rows.at(i).more && m_rows.at(i).id == id && m_rows.at(i).profile == profile)
            at = i;
    qsizetype start = at, end = at + 1;
    while (start > 0 && !m_rows.at(start - 1).more && !m_rows.at(start - 1).hit && m_sections.value(start - 1) == m_sections.value(at))
        --start;
    while (end < m_rows.size() && !m_rows.at(end).more && !m_rows.at(end).hit && m_sections.value(end) == m_sections.value(at))
        ++end;
    QStringList group;
    for (qsizetype i = start; i < end; ++i)
        group << orderKey(m_rows.at(i));
    group.move(at - start, at - start + delta);
    QStringList order = BotOrder::placed(group, *m_chatOrder);
    if (order.size() > 1000)
        order = order.mid(order.size() - 1000);
    emit chatOrderMoved(order);
}

void SessionModel::setCurrent(const QString &current) {
    if (current == m_current)
        return;
    m_current = current;
    if (!m_rows.isEmpty())
        emit dataChanged(index(0), index(int(m_rows.size()) - 1), {CurrentRole});
}

void SessionModel::markRead(const QString &profile, const QString &id) {
    for (int row = 0; row < m_rows.size(); ++row)
        if (m_rows[row].id == id && m_rows[row].profile == profile && m_rows[row].unread) {
            m_rows[row].unread = false;
            emit dataChanged(index(row), index(row), {UnreadRole});
        }
}

QVariant BotModel::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() >= m_bots.size())
        return {};
    const Bot &bot = m_bots.at(index.row());
    const bool current = bot.profile == m_current;
    switch (role) {
    case ProfileRole: return bot.profile;
    case NameRole: return bot.name;
    case LineRole: return bot.line;
    case HeadRole: return Heads::source(bot.head, current && m_working ? QStringLiteral("thinking") : QStringLiteral("idle"));
    case CurrentRole: return current;
    case WorkingRole: return current && m_working;
    case TileRole: return m_tiles.value(index.row());
    case SectionRole: return m_sections.value(index.row());
    case PinnedRole: return bot.pinned();
    case HiddenRole: return bot.hidden();
    case TimeRole: return Sessions::timeLabel(bot.lastActive, m_now);
    // The first row under its heading, which draws the heading.
    case FirstRole: return !m_tiles.value(index.row()) && (index.row() == 0 || m_tiles.value(index.row() - 1)
                                                           || m_sections.value(index.row() - 1) != m_sections.value(index.row()));
    case PresenceRole: return m_presence.value(bot.profile);
    case PresenceBrowserRole: return m_presenceBrowsers.contains(bot.profile);
    }
    return {};
}

QHash<int, QByteArray> BotModel::roleNames() const {
    return {{ProfileRole, "profile"}, {NameRole, "name"}, {LineRole, "line"}, {HeadRole, "head"}, {CurrentRole, "current"},
            {WorkingRole, "working"}, {TileRole, "tile"}, {SectionRole, "section"}, {PinnedRole, "pinned"},
            {HiddenRole, "hidden"}, {TimeRole, "time"}, {FirstRole, "first"}, {PresenceRole, "presence"},
            {PresenceBrowserRole, "presenceBrowser"}};
}

namespace BotOrder {
QStringList nextPins(const QStringList &saved, const QStringList &before, const QStringList &after, int limit) {
    const QSet<QString> shown(before.cbegin(), before.cend());
    qsizetype next = 0;
    QStringList placed;
    for (const QString &key : saved)
        placed << (shown.contains(key) && next < after.size() ? after.at(next++) : key);
    for (; next < after.size(); ++next)
        placed << after.at(next);
    qsizetype extra = placed.size() - limit;
    if (extra <= 0)
        return placed;
    QStringList kept;
    for (const QString &key : std::as_const(placed)) {
        if (!shown.contains(key) && extra > 0) {
            --extra;
            continue;
        }
        kept << key;
    }
    return kept;
}

QStringList ordered(const QStringList &rows, const QStringList &ids) {
    if (ids.isEmpty() || rows.isEmpty())
        return rows;
    const QSet<QString> inBlock(rows.cbegin(), rows.cend());
    QSet<QString> seen;
    QStringList named;
    for (const QString &key : ids)
        if (inBlock.contains(key) && !seen.contains(key)) {
            seen.insert(key);
            named << key;
        }
    qsizetype firstNamed = -1;
    for (qsizetype i = 0; i < rows.size() && firstNamed < 0; ++i)
        if (seen.contains(rows.at(i)))
            firstNamed = i;
    QStringList newer, older;
    for (qsizetype i = 0; i < rows.size(); ++i) {
        if (seen.contains(rows.at(i)))
            continue;
        seen.insert(rows.at(i));
        (firstNamed >= 0 && i < firstNamed ? newer : older) << rows.at(i);
    }
    return newer + named + older;
}

QStringList placed(const QStringList &rows, const QStringList &saved) {
    QSet<QString> seen;
    QStringList next;
    for (const QString &key : saved)
        if (!seen.contains(key)) {
            seen.insert(key);
            next << key;
        }
    for (const QString &key : rows)
        if (!seen.contains(key)) {
            seen.insert(key);
            next << key;
        }
    QSet<QString> unique;
    QStringList queue;
    for (const QString &key : rows)
        if (!unique.contains(key)) {
            unique.insert(key);
            queue << key;
        }
    qsizetype at = 0;
    for (QString &key : next)
        if (unique.contains(key) && at < queue.size())
            key = queue.at(at++);
    return next;
}
} // namespace BotOrder

void BotModel::set(const QList<Bot> &bots, const QDateTime &now) {
    m_given = bots;
    m_now = now;
    rebuild();
}

void BotModel::rebuild() {
    beginResetModel();
    const QList<Bot> &bots = m_given;
    // Pinned first, then newest; ties keep the gateway's order.
    QList<Bot> sorted = bots;
    std::stable_sort(sorted.begin(), sorted.end(), [](const Bot &a, const Bot &b) {
        if (a.pinned() != b.pinned())
            return a.pinned();
        return a.lastActive > b.lastActive;
    });
    QList<Bot> tiles, pinnedRows, rest, hidden;
    QStringList sectionOrder;
    QHash<QString, QList<Bot>> sections;
    QHash<QString, QString> sectionNames;
    // Tiles: the first six visible pins, in your tile order first, never-placed pins after in sort order.
    QList<Bot> pins;
    for (const Bot &bot : std::as_const(sorted))
        if (bot.pinned() && !bot.hidden())
            pins.append(bot);
    std::stable_sort(pins.begin(), pins.end(), [this](const Bot &a, const Bot &b) {
        const qsizetype x = m_pinOrder.indexOf(a.profile), y = m_pinOrder.indexOf(b.profile);
        return (x < 0 ? std::numeric_limits<qsizetype>::max() : x) < (y < 0 ? std::numeric_limits<qsizetype>::max() : y);
    });
    for (const Bot &bot : std::as_const(pins))
        (tiles.size() < MaxTiles ? tiles : pinnedRows).append(bot);
    for (const Bot &bot : std::as_const(sorted)) {
        if (bot.hidden()) {
            hidden.append(bot);
        } else if (bot.pinned()) {
            continue; // a pinned bot is in the Pinned section, even before its meta says so
        } else if (!bot.sectionId().isEmpty() && bot.sectionId() != PinnedSection) {
            if (!sections.contains(bot.sectionId()))
                sectionOrder.append(bot.sectionId());
            sections[bot.sectionId()].append(bot);
            if (!bot.sectionName().trimmed().isEmpty())
                sectionNames.insert(bot.sectionId(), bot.sectionName().trimmed());
        } else {
            rest.append(bot);
        }
    }
    m_bots.clear();
    m_sections.clear();
    m_tiles.clear();
    const auto add = [this](const QList<Bot> &list, const QString &heading, bool tile) {
        for (const Bot &bot : list) {
            m_bots.append(bot);
            m_sections.append(heading);
            m_tiles.append(tile);
        }
    };
    // Sort By › Manual: every block draws its rows in your order; the tiles keep their own.
    const auto manual = [this](const QList<Bot> &block) {
        if (!m_rowOrder)
            return block;
        QStringList ids;
        QHash<QString, Bot> byId;
        for (const Bot &bot : block) {
            ids << bot.profile;
            byId.insert(bot.profile, bot);
        }
        QList<Bot> out;
        for (const QString &id : BotOrder::ordered(ids, *m_rowOrder))
            out << byId.value(id);
        return out;
    };
    add(tiles, {}, true);
    add(manual(pinnedRows), QObject::tr("Pinned"), false);
    for (const QString &id : std::as_const(sectionOrder))
        add(manual(sections.value(id)), sectionNames.value(id, QObject::tr("Section")), false);
    add(manual(rest), {}, false); // the rest last, with no heading (spec 02 §7.4)
    add(manual(hidden), QObject::tr("Hidden"), false);
    endResetModel();
    emit countChanged();
}

QList<QStringList> BotModel::blocks() const {
    QList<QStringList> out;
    for (qsizetype i = 0; i < m_bots.size(); ++i) {
        if (m_tiles.value(i))
            continue;
        if (out.isEmpty() || i == 0 || m_tiles.value(i - 1) || m_sections.value(i) != m_sections.value(i - 1))
            out.append(QStringList());
        out.last() << m_bots.at(i).profile;
    }
    return out;
}

void BotModel::setManual(bool manual) {
    if (manual == m_rowOrder.has_value())
        return;
    if (manual) {
        QStringList rows;
        for (const QStringList &block : blocks())
            rows += block;
        m_rowOrder = rows; // every row stays where it is now
    } else {
        m_rowOrder.reset();
    }
    rebuild();
    emit ordersChanged();
}

void BotModel::setOrders(const QStringList &pinOrder, const std::optional<QStringList> &rowOrder) {
    if (pinOrder == m_pinOrder && rowOrder == m_rowOrder)
        return;
    m_pinOrder = pinOrder.mid(0, BotOrder::PinLimit);
    m_rowOrder = rowOrder;
    rebuild();
}

QVariantList BotModel::tileMoves(const QString &profile) const {
    QStringList tiles;
    for (qsizetype i = 0; i < m_bots.size(); ++i)
        if (m_tiles.value(i))
            tiles << m_bots.at(i).profile;
    const qsizetype at = tiles.indexOf(profile);
    QVariantList out;
    if (at > 0)
        out << -1;
    if (at >= 0 && at + 1 < tiles.size())
        out << 1;
    return out;
}

QVariantList BotModel::rowMoves(const QString &profile) const {
    QVariantList out;
    if (!m_rowOrder)
        return out;
    for (const QStringList &block : blocks()) {
        const qsizetype at = block.indexOf(profile);
        if (at < 0)
            continue;
        if (at > 0)
            out << -1;
        if (at + 1 < block.size())
            out << 1;
    }
    return out;
}

void BotModel::moveTile(const QString &profile, int delta) {
    QStringList before;
    for (qsizetype i = 0; i < m_bots.size(); ++i)
        if (m_tiles.value(i))
            before << m_bots.at(i).profile;
    const qsizetype at = before.indexOf(profile), to = at + delta;
    if (at < 0 || to < 0 || to >= before.size())
        return;
    QStringList after = before;
    after.move(at, to);
    m_pinOrder = BotOrder::nextPins(m_pinOrder, before, after);
    rebuild();
    emit ordersChanged();
}

void BotModel::moveRow(const QString &profile, int delta) {
    if (!m_rowOrder)
        return;
    for (const QStringList &block : blocks()) {
        const qsizetype at = block.indexOf(profile), to = at + delta;
        if (at < 0 || to < 0 || to >= block.size())
            continue;
        QStringList rows = block;
        rows.move(at, to);
        m_rowOrder = BotOrder::placed(rows, *m_rowOrder);
        rebuild();
        emit ordersChanged();
        return;
    }
}

QJsonObject BotModel::syncDocument() const {
    return {{"pinOrder", QJsonArray::fromStringList(m_pinOrder)},
            {"rowOrder", m_rowOrder ? QJsonValue(QJsonArray::fromStringList(*m_rowOrder)) : QJsonValue(QJsonValue::Null)}};
}

void BotModel::adoptSynced(const QJsonObject &doc, int merge) {
    // GatewaySync::Merge: Replace 0, FirstContact 1, Rebase 2. On a rebase this device's order is the newest word.
    if (merge == 2)
        return;
    QStringList pins;
    for (const QJsonValue &v : doc.value("pinOrder").toArray())
        if (v.isString())
            pins << v.toString();
    QStringList pinOrder = m_pinOrder;
    if (!(merge == 1 && pins.isEmpty()))
        pinOrder = pins.mid(0, BotOrder::PinLimit);
    std::optional<QStringList> rowOrder = m_rowOrder;
    if (doc.value("rowOrder").isArray()) {
        QStringList rows;
        for (const QJsonValue &v : doc.value("rowOrder").toArray())
            if (v.isString())
                rows << v.toString();
        rowOrder = rows;
    } else if (merge == 0) {
        rowOrder.reset();
    }
    setOrders(pinOrder, rowOrder);
}

int BotModel::hiddenCount() const {
    return int(std::count_if(m_bots.cbegin(), m_bots.cend(), [](const Bot &bot) { return bot.hidden(); }));
}

const BotModel::Bot *BotModel::find(const QString &profile) const {
    for (const Bot &bot : m_bots)
        if (bot.profile == profile)
            return &bot;
    return nullptr;
}

void BotModel::setCurrent(const QString &profile, bool working) {
    if (profile == m_current && working == m_working)
        return;
    m_current = profile;
    m_working = working;
    if (!m_bots.isEmpty())
        emit dataChanged(index(0), index(int(m_bots.size()) - 1), {CurrentRole, WorkingRole, HeadRole});
}

void BotModel::setPresence(const QHash<QString, QString> &lines, const QSet<QString> &browsers) {
    if (lines == m_presence && browsers == m_presenceBrowsers)
        return;
    m_presence = lines;
    m_presenceBrowsers = browsers;
    if (!m_bots.isEmpty())
        emit dataChanged(index(0), index(int(m_bots.size()) - 1), {PresenceRole, PresenceBrowserRole});
}

namespace Heads {
QString source(const Head &head, const QString &state) {
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("color"), head.color);
    query.addQueryItem(QStringLiteral("form"), head.form);
    query.addQueryItem(QStringLiteral("look"), head.look);
    query.addQueryItem(QStringLiteral("specs"), head.specs);
    query.addQueryItem(QStringLiteral("mouth"), head.mouth);
    query.addQueryItem(QStringLiteral("tile"), head.tile);
    query.addQueryItem(QStringLiteral("blush"), head.blush ? QStringLiteral("1") : QStringLiteral("0"));
    query.addQueryItem(QStringLiteral("seed"), QString::number(head.seed));
    query.addQueryItem(QStringLiteral("state"), state);
    return QStringLiteral("image://head/shape?") + query.toString(QUrl::FullyEncoded);
}

Head fromSource(const QString &id, QString *state) {
    const QUrlQuery query(id.section(QLatin1Char('?'), 1));
    QJsonObject raw{{"theme", "shape"}, {"v", 6}};
    for (const char *key : {"color", "form", "look", "specs", "mouth", "tile"})
        raw.insert(QLatin1String(key), query.queryItemValue(QLatin1String(key), QUrl::FullyDecoded));
    raw.insert("blush", query.queryItemValue(QStringLiteral("blush")) == QLatin1String("1"));
    raw.insert("seed", query.queryItemValue(QStringLiteral("seed")).toDouble());
    if (state)
        *state = query.queryItemValue(QStringLiteral("state"));
    return parse(raw).value_or(Head{});
}
} // namespace Heads
