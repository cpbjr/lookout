// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "diagnostics.h"
#include "artifactspage.h"
#include "sheets.h"
#include "workbook.h"

#include <QCryptographicHash>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUrl>
#include <QUrlQuery>
#include <algorithm>
#include <memory>

#include "attachments.h"
#include "gatewayclient.h"
#include "sessions.h"

// ---- ArtifactModel

QVariant ArtifactModel::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() >= m_rows.size())
        return {};
    const Row &row = m_rows.at(index.row());
    switch (role) {
    case KeyRole: return row.key;
    case KindRole: return row.kind;
    case LabelRole: return row.label;
    case SubtitleRole: return row.subtitle;
    case GlyphRole: return row.glyph;
    case HeadingRole: return row.heading;
    case FirstRole: return row.first;
    case ValueRole: return row.value;
    case SourceRole: return row.source;
    case FailedRole: return row.failed;
    }
    return {};
}

QHash<int, QByteArray> ArtifactModel::roleNames() const {
    return {{KeyRole, "key"}, {KindRole, "kind"}, {LabelRole, "label"}, {SubtitleRole, "subtitle"}, {GlyphRole, "glyph"},
            {HeadingRole, "heading"}, {FirstRole, "first"}, {ValueRole, "value"}, {SourceRole, "source"},
            {FailedRole, "failed"}};
}

void ArtifactModel::set(const QList<Row> &rows) {
    bool same = rows.size() == m_rows.size();
    for (int i = 0; same && i < rows.size(); ++i)
        same = rows.at(i).key == m_rows.at(i).key;
    if (same) {
        for (int i = 0; i < rows.size(); ++i) {
            m_rows[i] = rows.at(i);
            emit dataChanged(index(i), index(i));
        }
        return;
    }
    beginResetModel();
    m_rows = rows;
    endResetModel();
    emit countChanged();
}

void ArtifactModel::setPreview(const QString &key, const QString &source, const QString &failed) {
    for (int i = 0; i < m_rows.size(); ++i) {
        if (m_rows.at(i).key != key)
            continue;
        m_rows[i].source = source;
        m_rows[i].failed = failed;
        emit dataChanged(index(i), index(i), {SourceRole, FailedRole});
    }
}

// ---- ArtifactsPage

namespace {
constexpr int Slots = 3;
const QString Sep = QStringLiteral("\x1f");

QString chatStamp(const QJsonObject &row) {
    if (!row.contains("message_count") && !row.contains("last_active"))
        return {};
    return QStringLiteral("%1|%2|%3").arg(row.value("message_count").toVariant().toString(),
                                          row.value("last_active").toVariant().toString(), row.value("title").toString());
}

double newest(const Artifacts::Session &s) { return std::max(s.lastActive, s.startedAt); }
} // namespace

ArtifactsPage::ArtifactsPage(GatewayClient *client, BotModel *bots, QObject *parent)
    : QObject(parent), m_client(client), m_bots(bots) {
    m_landed.setSingleShot(true);
    m_landed.setInterval(1000);
    connect(&m_landed, &QTimer::timeout, this, &ArtifactsPage::rebuild);
}

void ArtifactsPage::setClock(std::function<QDateTime()> now, const QTimeZone &zone) {
    m_now = std::move(now);
    m_zone = zone;
    rebuild();
}

QStringList ArtifactsPage::profiles() const {
    QStringList out;
    for (const BotModel::Bot &bot : m_bots->bots())
        if (!bot.profile.isEmpty() && !out.contains(bot.profile))
            out << bot.profile;
    if (out.isEmpty())
        out << QStringLiteral("default");
    return out;
}

QStringList ArtifactsPage::empty() const {
    const QString words = m_search.simplified();
    if (!words.isEmpty()) {
        const QString kind = m_filter == u"images" ? tr("No images match. Try All, or another word.")
                           : m_filter == u"files" ? tr("No files match. Try All, or another word.")
                           : m_filter == u"links" ? tr("No links match. Try All, or another word.")
                           : tr("Check the spelling, or try another word.");
        return {tr("No Results for “%1”").arg(words), kind};
    }
    const QStringList all = profiles();
    QString bot;
    if (all.size() == 1)
        if (const BotModel::Bot *one = m_bots->find(all.first()))
            bot = one->name;
    return Artifacts::emptyWords(m_filter, bot);
}

void ArtifactsPage::show() {
    if (!m_shown) {
        m_shown = true;
        emit shownChanged();
    }
    if (!m_loading && (!m_lastPass.isValid() || m_lastPass.elapsed() > 60 * 1000))
        pass();
}

void ArtifactsPage::hide() {
    if (!m_shown)
        return;
    m_shown = false;
    closeText();
    emit shownChanged();
}

void ArtifactsPage::refresh() {
    m_unavailable.clear();
    m_previewFailed.clear();
    m_previews.clear();
    rebuild();
    pass();
}

void ArtifactsPage::connectionReady() {
    if (m_shown)
        pass();
}

void ArtifactsPage::reset() {
    ++m_generation;
    ++m_openGeneration;
    m_chats.clear();
    m_queue.clear();
    m_reading = m_listing = 0;
    m_failedLists.clear();
    m_byKey.clear();
    m_found.clear();
    m_previews.clear();
    m_previewFailed.clear();
    m_previewing.clear();
    m_unavailable.clear();
    m_hidden.clear();
    m_store.clear();
    m_lastPass.invalidate();
    m_loading = m_loaded = false;
    m_error.clear();
    m_landed.stop();
    if (!m_opening.isEmpty()) {
        m_opening.clear();
        emit openingChanged();
    }
    closeText();
    rebuild();
    emit stateChanged();
}

void ArtifactsPage::pickFilter(const QString &filter) {
    static const QStringList known{QStringLiteral("all"), QStringLiteral("images"), QStringLiteral("files"), QStringLiteral("links")};
    if (!known.contains(filter) || filter == m_filter)
        return;
    m_filter = filter;
    rebuild();
}

void ArtifactsPage::setSearch(const QString &search) {
    if (search == m_search)
        return;
    m_search = search;
    rebuild();
}

void ArtifactsPage::setUnavailableOpen(bool open) {
    if (open == m_unavailableOpen)
        return;
    m_unavailableOpen = open;
    rebuild();
}

QString ArtifactsPage::removeTitle(const QString &key) const {
    const Artifacts::Record *r = record(key);
    return !r || r->label.isEmpty() ? tr("Remove This Artifact?") : tr("Remove “%1”?").arg(r->label);
}

QString ArtifactsPage::removeMessage() const {
    return tr("It’s removed from Artifacts in every chat that names it. The file or link itself isn’t deleted. "
              "This can’t be undone.");
}

void ArtifactsPage::remove(const QString &key) {
    const Artifacts::Record *r = record(key);
    if (!r)
        return;
    m_hidden.insert(hideKey(*r));
    saveHidden();
    rebuild();
    emit notice(tr("Removed"));
    emit hiddenChanged();
}

// ---- What was found, kept per gateway between launches (§5.3)

namespace {
constexpr auto IndexVersion = "lookout-1";
constexpr qint64 IndexLimit = 4 * 1024 * 1024;

QJsonObject recordJson(const Artifacts::Record &r) {
    return {{"id", r.id}, {"kind", Artifacts::kindName(r.kind)}, {"value", r.value}, {"href", r.href}, {"label", r.label},
            {"session", r.sessionId}, {"profile", r.profile}, {"title", r.sessionTitle}, {"at", r.timestamp},
            {"repeats", r.repeats}};
}

Artifacts::Record recordFrom(const QJsonObject &j) {
    Artifacts::Record r;
    r.id = j.value("id").toString();
    const QString kind = j.value("kind").toString();
    r.kind = kind == u"image" ? Artifacts::Kind::Image : kind == u"file" ? Artifacts::Kind::File : Artifacts::Kind::Link;
    r.value = j.value("value").toString();
    r.href = j.value("href").toString();
    r.label = j.value("label").toString();
    r.sessionId = j.value("session").toString();
    r.profile = j.value("profile").toString();
    r.sessionTitle = j.value("title").toString();
    r.timestamp = j.value("at").toDouble();
    r.repeats = j.value("repeats").toInt();
    return r;
}

QJsonObject sessionJson(const Artifacts::Session &s) {
    return {{"id", s.id}, {"profile", s.profile}, {"title", s.title}, {"preview", s.preview}, {"last_active", s.lastActive},
            {"started_at", s.startedAt}, {"message_count", s.messageCount}, {"has_cwd", s.hasCwd}, {"cwd", s.cwd}};
}

Artifacts::Session sessionFrom(const QJsonObject &j) {
    Artifacts::Session s;
    s.id = j.value("id").toString();
    s.profile = j.value("profile").toString();
    s.title = j.value("title").toString();
    s.preview = j.value("preview").toString();
    s.lastActive = j.value("last_active").toDouble();
    s.startedAt = j.value("started_at").toDouble();
    s.messageCount = j.value("message_count").toInt();
    s.hasCwd = j.value("has_cwd").toBool();
    s.cwd = j.value("cwd").toString();
    return s;
}
} // namespace

void ArtifactsPage::setStore(const QString &directory) {
    if (directory == m_store)
        return;
    m_store = directory;
    m_chats.clear();
    m_hidden.clear();
    m_lastPass.invalidate();
    if (!m_store.isEmpty()) {
        QFile index(m_store + QStringLiteral("/artifacts-index.json"));
        if (index.size() <= IndexLimit && index.open(QIODevice::ReadOnly)) {
            const QJsonObject saved = QJsonDocument::fromJson(index.readAll()).object();
            if (saved.value("version").toString() == QLatin1String(IndexVersion))
                for (const QJsonValue &value : saved.value("chats").toArray()) {
                    const QJsonObject entry = value.toObject();
                    Chat chat;
                    chat.session = sessionFrom(entry.value("session").toObject());
                    chat.stamp = entry.value("stamp").toString();
                    chat.read = !chat.stamp.isEmpty();
                    for (const QJsonValue &r : entry.value("found").toArray())
                        chat.found << recordFrom(r.toObject());
                    if (!chat.session.id.isEmpty())
                        m_chats.insert(chat.session.profile + Sep + chat.session.id, chat);
                }
        }
        QFile hidden(m_store + QStringLiteral("/artifacts-hidden.json"));
        if (hidden.open(QIODevice::ReadOnly))
            for (const QJsonValue &value : QJsonDocument::fromJson(hidden.readAll()).array())
                m_hidden.insert(value.toString());
        if (!m_chats.isEmpty())
            m_loaded = true;
    }
    rebuild();
    emit stateChanged();
}

void ArtifactsPage::saveIndex() const {
    if (m_store.isEmpty())
        return;
    // Newest chats first; past the limit the oldest go.
    QList<const Chat *> chats;
    for (const Chat &chat : m_chats)
        if (chat.read)
            chats << &chat;
    std::sort(chats.begin(), chats.end(), [](const Chat *a, const Chat *b) { return newest(a->session) > newest(b->session); });
    QJsonArray list;
    qint64 size = 0;
    for (const Chat *chat : std::as_const(chats)) {
        QJsonArray found;
        for (const Artifacts::Record &r : chat->found)
            found.append(recordJson(r));
        const QJsonObject entry{{"session", sessionJson(chat->session)}, {"stamp", chat->stamp}, {"found", found}};
        size += QJsonDocument(entry).toJson(QJsonDocument::Compact).size();
        if (size > IndexLimit)
            break;
        list.append(entry);
    }
    QDir().mkpath(m_store);
    QSaveFile out(m_store + QStringLiteral("/artifacts-index.json"));
    if (out.open(QIODevice::WriteOnly)) {
        out.write(QJsonDocument(QJsonObject{{"version", IndexVersion}, {"chats", list}}).toJson(QJsonDocument::Compact));
        if (out.commit())
            QFile::setPermissions(out.fileName(), QFile::ReadOwner | QFile::WriteOwner);
    }
}

void ArtifactsPage::saveHidden() const {
    if (m_store.isEmpty())
        return;
    QJsonArray keys;
    QStringList sorted(m_hidden.begin(), m_hidden.end());
    sorted.sort();
    for (const QString &key : std::as_const(sorted))
        keys.append(key);
    QDir().mkpath(m_store);
    QSaveFile out(m_store + QStringLiteral("/artifacts-hidden.json"));
    if (out.open(QIODevice::WriteOnly)) {
        out.write(QJsonDocument(keys).toJson(QJsonDocument::Compact));
        if (out.commit())
            QFile::setPermissions(out.fileName(), QFile::ReadOwner | QFile::WriteOwner);
    }
}

// ---- Reading

// §5.2: each bot's recent chats, three bots at a time; then the chats that changed, newest first, three at a time.
void ArtifactsPage::pass() {
    if (m_client->status() != GatewayClient::Status::Connected) {
        if (m_found.isEmpty()) {
            m_error = tr("You're offline.");
            emit stateChanged();
        }
        return;
    }
    const int generation = ++m_generation;
    m_loading = true;
    m_error.clear();
    m_failedLists.clear();
    m_failedChats = 0;
    m_chatsThisPass = 0;
    m_queue.clear();
    m_reading = 0;
    m_lastPass.start();
    emit stateChanged();

    auto pending = std::make_shared<QStringList>(profiles());
    auto seen = std::make_shared<QSet<QString>>();     // chats still listed by a bot whose list worked
    auto worked = std::make_shared<QSet<QString>>();   // the bots whose list worked
    auto next = std::make_shared<std::function<void()>>();
    *next = [this, generation, pending, seen, worked, next] {
        if (generation != m_generation)
            return;
        while (m_listing < Slots && !pending->isEmpty()) {
            const QString profile = pending->takeFirst();
            ++m_listing;
            QUrlQuery query;
            query.addQueryItem(QStringLiteral("limit"), QString::number(ChatsPerBot));
            query.addQueryItem(QStringLiteral("offset"), QStringLiteral("0"));
            query.addQueryItem(QStringLiteral("min_messages"), QStringLiteral("1"));
            query.addQueryItem(QStringLiteral("archived"), QStringLiteral("exclude"));
            query.addQueryItem(QStringLiteral("order"), QStringLiteral("recent"));
            query.addQueryItem(QStringLiteral("profile"), profile);
            m_client->get(QStringLiteral("/api/profiles/sessions"), query,
                          [this, generation, profile, seen, worked, next](int status, const QByteArray &body) {
                if (generation != m_generation)
                    return;
                --m_listing;
                const QJsonDocument doc = QJsonDocument::fromJson(body);
                if (status != 200 || (!doc.isArray() && !doc.object().value("sessions").isArray())) {
                    const BotModel::Bot *bot = m_bots->find(profile);
                    m_failedLists << (bot && !bot->name.isEmpty() ? bot->name : profile);
                } else {
                    worked->insert(profile);
                    const QJsonArray rows = doc.isArray() ? doc.array() : doc.object().value("sessions").toArray();
                    for (const QJsonValue &value : rows) {
                        const QJsonObject row = value.toObject();
                        const Artifacts::Session session = Artifacts::sessionFromJson(row, profile);
                        if (session.id.isEmpty())
                            continue;
                        const QString key = session.profile + Sep + session.id;
                        seen->insert(key);
                        Chat &chat = m_chats[key];
                        const QString stamp = chatStamp(row);
                        // A chat whose stamp is unchanged keeps what was found in it.
                        if (!chat.read || stamp.isEmpty() || stamp != chat.stamp)
                            chat.read = false;
                        chat.session = session;
                        chat.stamp = stamp;
                    }
                }
                if (m_listing > 0) {
                    (*next)();
                    return;
                }
                // Every list is in. Chats that left a listed bot's window go; a failed bot's chats stay.
                for (auto it = m_chats.begin(); it != m_chats.end();) {
                    if (worked->contains(it->session.profile) && !seen->contains(it.key()))
                        it = m_chats.erase(it);
                    else
                        ++it;
                }
                listed();
            });
        }
    };
    (*next)();
}

void ArtifactsPage::listed() {
    if (!m_failedLists.isEmpty())
        emit notice(Diagnostics::failed(tr("Couldn’t list %1’s chats, so their artifacts are missing.").arg(m_failedLists.join(QStringLiteral(", ")))));
    if (m_failedLists.size() == profiles().size() && m_chats.isEmpty()) {
        m_loading = false;
        m_error = tr("Couldn't list the bots' chats.");
        emit stateChanged();
        return;
    }
    QList<const Chat *> stale;
    for (const Chat &chat : std::as_const(m_chats))
        if (!chat.read)
            stale << &chat;
    std::sort(stale.begin(), stale.end(), [](const Chat *a, const Chat *b) { return newest(a->session) > newest(b->session); });
    for (const Chat *chat : std::as_const(stale))
        m_queue << chat->session.profile + Sep + chat->session.id;
    m_chatsThisPass = int(m_queue.size());
    rebuild();
    readNext();
}

void ArtifactsPage::readNext() {
    while (m_reading < Slots && !m_queue.isEmpty()) {
        const QString key = m_queue.takeFirst();
        if (!m_chats.contains(key))
            continue;
        ++m_reading;
        readPage(key, m_generation, 0, {});
    }
    if (m_reading == 0 && m_queue.isEmpty())
        finish();
}

// A transcript a page at a time, oldest first; the next page while a page comes back full (§5.2).
void ArtifactsPage::readPage(const QString &chatKey, int generation, int offset, QList<Artifacts::Record> found) {
    const Artifacts::Session session = m_chats.value(chatKey).session;
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("profile"), session.profile);
    query.addQueryItem(QStringLiteral("limit"), QStringLiteral("100"));
    query.addQueryItem(QStringLiteral("offset"), QString::number(offset));
    query.addQueryItem(QStringLiteral("order"), QStringLiteral("oldest"));
    query.addQueryItem(QStringLiteral("include_compacted"), QStringLiteral("true"));
    m_client->get(QStringLiteral("/api/sessions/%1/messages").arg(QString::fromLatin1(QUrl::toPercentEncoding(session.id))), query,
                  [this, chatKey, generation, offset, session, found](int status, const QByteArray &body) mutable {
        if (generation != m_generation)
            return;
        // HQ's safe-load limit: a page past it fails the chat.
        if (status != 200 || body.size() > 32'000'000) {
            chatDone(chatKey, generation, false, {});
            return;
        }
        const QJsonObject page = QJsonDocument::fromJson(body).object();
        const QJsonArray messages = page.value("messages").toArray();
        found += Artifacts::collect(session, messages, double(m_now().toMSecsSinceEpoch()));
        const QJsonValue pagination = page.value("pagination");
        const int limit = pagination.toObject().value("limit").toInt();
        if (pagination.isObject() && limit > 0 && messages.size() == limit) {
            readPage(chatKey, generation, offset + int(messages.size()), found);
            return;
        }
        chatDone(chatKey, generation, true, found);
    });
}

void ArtifactsPage::chatDone(const QString &chatKey, int generation, bool ok, const QList<Artifacts::Record> &found) {
    if (generation != m_generation)
        return;
    --m_reading;
    auto it = m_chats.find(chatKey);
    if (it != m_chats.end()) {
        if (ok) {
            it->found = found;
            it->read = true;
        } else {
            ++m_failedChats; // keeps what it had, and is read again next pass
        }
    }
    if (!m_landed.isActive())
        m_landed.start();
    readNext();
}

void ArtifactsPage::finish() {
    m_landed.stop();
    const bool was = m_loading;
    m_loading = false;
    m_loaded = true;
    rebuild();
    saveIndex();
    if (m_failedChats > 0 && was)
        emit notice(tr("Skipped %1 of %2 recent sessions while indexing artifacts.").arg(m_failedChats).arg(m_chatsThisPass));
    if (m_found.isEmpty() && m_failedChats > 0 && m_failedChats == m_chatsThisPass)
        m_error = tr("Couldn't read the bots' recent chats.");
    emit stateChanged();
}

// ---- The lists

// The key Remove hides by: the bot and the path or address, in every chat that names it (§5.5).
QString ArtifactsPage::hideKey(const Artifacts::Record &r) {
    return (r.profile.isEmpty() ? QStringLiteral("default") : r.profile) + Sep + r.value;
}

bool ArtifactsPage::matches(const Artifacts::Record &r) const {
    const QStringList words = m_search.simplified().split(QLatin1Char(' '), Qt::SkipEmptyParts);
    const QString text = r.label + QLatin1Char(' ') + r.value + QLatin1Char(' ') + r.sessionTitle;
    for (const QString &word : words)
        if (!text.contains(word, Qt::CaseInsensitive))
            return false;
    return true;
}

void ArtifactsPage::rebuild() {
    QList<Artifacts::Record> all;
    for (const Chat &chat : std::as_const(m_chats))
        all += chat.found;
    m_found.clear();
    for (const Artifacts::Record &r : Artifacts::unique(all))
        if (!m_hidden.contains(hideKey(r)))
            m_found << r;
    m_byKey.clear();
    for (const Artifacts::Record &r : std::as_const(m_found))
        m_byKey.insert(r.id, r);

    const QDateTime now = m_now();
    QList<ArtifactModel::Row> images, rows, gone;
    QString lastHeading;
    for (const Artifacts::Record &r : std::as_const(m_found)) {
        if (!matches(r))
            continue;
        ArtifactModel::Row row;
        row.key = r.id;
        row.kind = Artifacts::kindName(r.kind);
        row.label = r.label;
        row.value = r.value;
        const bool unavailable = m_unavailable.contains(r.id);
        if (r.kind == Artifacts::Kind::Image && !unavailable) {
            if (m_filter == u"files" || m_filter == u"links")
                continue;
            row.subtitle = r.sessionTitle;
            if (r.value.startsWith(QLatin1String("data:image/")))
                row.source = r.value;
            else
                row.source = m_previews.value(r.id);
            row.failed = m_previewFailed.value(r.id);
            images << row;
            continue;
        }
        const bool fits = m_filter == u"all" || (m_filter == u"images" && r.kind == Artifacts::Kind::Image)
                          || (m_filter == u"files" && r.kind == Artifacts::Kind::File)
                          || (m_filter == u"links" && r.kind == Artifacts::Kind::Link);
        if (!fits)
            continue;
        row.subtitle = Artifacts::rowSubtitle(r, now, m_zone);
        row.glyph = r.kind == Artifacts::Kind::Image ? QStringLiteral("🖼") : Artifacts::fileGlyph(r);
        // Files and pictures the gateway can't find collect at the end, behind Unavailable (N).
        if (unavailable) {
            row.heading = tr("Unavailable (%1)").arg(0);
            gone << row;
            continue;
        }
        row.heading = Artifacts::dayHeading(r.timestamp, now, m_zone);
        row.first = row.heading != lastHeading;
        lastHeading = row.heading;
        rows << row;
    }
    m_imageCount = int(images.size());
    if (m_filter == u"all" && images.size() > ImagesOnAll)
        images = images.mid(0, ImagesOnAll);
    m_unavailableCount = int(gone.size());
    if (m_unavailableOpen)
        for (int i = 0; i < gone.size(); ++i) {
            gone[i].heading = tr("Unavailable (%1)").arg(gone.size());
            gone[i].first = i == 0;
            rows << gone.at(i);
        }
    m_images.set(images);
    m_rows.set(rows);
    emit listChanged();
}

const Artifacts::Record *ArtifactsPage::record(const QString &key) const {
    const auto it = m_byKey.constFind(key);
    return it == m_byKey.constEnd() ? nullptr : &it.value();
}

QVariantMap ArtifactsPage::imageInfo(const QString &key) const {
    for (const ArtifactModel::Row &row : m_images.rows())
        if (row.key == key)
            return {{"label", row.label}, {"subtitle", row.subtitle}, {"source", row.source}, {"failed", row.failed}};
    return {};
}

QString ArtifactsPage::imageNeighbor(const QString &key, int step) const {
    const QList<ArtifactModel::Row> &rows = m_images.rows();
    for (int i = 0; i < rows.size(); ++i)
        if (rows.at(i).key == key) {
            const int at = i + step;
            return at >= 0 && at < rows.size() ? rows.at(at).key : QString();
        }
    return {};
}

QString ArtifactsPage::valueOf(const QString &key) const {
    const Artifacts::Record *r = record(key);
    return r ? r->value : QString();
}

QString ArtifactsPage::copyWord(const QString &key) const {
    const Artifacts::Record *r = record(key);
    return r && r->kind == Artifacts::Kind::Link ? tr("Copy Link") : tr("Copy Path");
}

void ArtifactsPage::showInChat(const QString &key) {
    if (const Artifacts::Record *r = record(key))
        emit openChat(r->profile.isEmpty() ? QStringLiteral("default") : r->profile, r->sessionId);
}

// ---- Pictures

QUrlQuery ArtifactsPage::fileQuery(const Artifacts::Record &record) const {
    QUrlQuery query;
    QString path = record.value;
    if (path.startsWith(QLatin1String("file://")))
        path = QUrl(path).toLocalFile();
    query.addQueryItem(QStringLiteral("path"), path);
    query.addQueryItem(QStringLiteral("session_id"), record.sessionId);
    query.addQueryItem(QStringLiteral("profile"), record.profile.isEmpty() ? QStringLiteral("default") : record.profile);
    return query;
}

void ArtifactsPage::preview(const QString &key) {
    const Artifacts::Record *r = record(key);
    if (!r || r->kind != Artifacts::Kind::Image || m_previews.contains(key) || m_previewFailed.contains(key)
        || m_previewing.contains(key) || r->value.startsWith(QLatin1String("data:")))
        return;
    // A picture on another site isn't fetched here; its tile opens it in the browser.
    if (r->value.startsWith(QLatin1String("http://"), Qt::CaseInsensitive) || r->value.startsWith(QLatin1String("https://"), Qt::CaseInsensitive)) {
        m_previewFailed.insert(key, tr("This image is on another site and couldn’t be shown here. Click Open to view it."));
        m_images.setPreview(key, {}, m_previewFailed.value(key));
        return;
    }
    if (m_client->status() != GatewayClient::Status::Connected)
        return;
    m_previewing.insert(key);
    const int generation = m_generation;
    m_client->get(QStringLiteral("/api/fs/read-data-url"), fileQuery(*r), [this, key, generation](int status, const QByteArray &body) {
        m_previewing.remove(key);
        if (generation != m_generation)
            return;
        const QString data = QJsonDocument::fromJson(body).object().value("dataUrl").toString();
        if (status == 200 && data.startsWith(QLatin1String("data:image/"))) {
            m_previews.insert(key, data);
            m_images.setPreview(key, data, {});
        } else {
            const QString why = status == 200 ? tr("The gateway didn't send a picture.") : Artifacts::failureWords(status, body, true);
            m_previewFailed.insert(key, why);
            m_images.setPreview(key, {}, why);
            if (status == 404 || status == 400) {
                m_unavailable.insert(key);
                if (!m_landed.isActive())
                    m_landed.start();
            }
        }
    });
}

// ---- Opening (§5.6)

void ArtifactsPage::open(const QString &key) {
    const Artifacts::Record *r = record(key);
    if (!r)
        return;
    const QString how = Artifacts::opens(*r);
    auto hand = [this](const QUrl &url) {
        if (m_opener)
            m_opener(url);
        else
            QDesktopServices::openUrl(url);
    };
    if (how == u"link" || r->value.startsWith(QLatin1String("http://"), Qt::CaseInsensitive)
        || r->value.startsWith(QLatin1String("https://"), Qt::CaseInsensitive)) {
        hand(QUrl(r->href.isEmpty() ? r->value : r->href));
        return;
    }
    if (r->value.startsWith(QLatin1String("data:")))
        return; // shown whole on its tile already
    // A CSV or TSV file reads as text for the grid; a workbook comes whole and opens in the grid too.
    openFile(*r, how == u"text" || Sheets::isSheet(r->label));
}

void ArtifactsPage::openFile(const Artifacts::Record &item, bool text) {
    if (m_client->status() != GatewayClient::Status::Connected) {
        emit notice(Diagnostics::failed(tr("Couldn’t open %1. You're offline.").arg(item.label)));
        return;
    }
    const int generation = ++m_openGeneration; // a newer open supersedes this one
    m_opening = item.id;
    emit openingChanged();
    const QString key = item.id;
    const QString label = item.label;
    const QString value = item.value;
    m_client->download(QStringLiteral("/api/fs/download"), fileQuery(item), text ? TextLimit : FileLimit,
                       [this, generation, key, label, value, text](int status, const QByteArray &body) {
        if (generation != m_openGeneration)
            return;
        m_opening.clear();
        emit openingChanged();
        // A text file too big for the viewer is opened by its app instead.
        if (text && status == 413) {
            if (const Artifacts::Record *r = this->record(key))
                openFile(*r, false);
            return;
        }
        if (status != 200) {
            emit notice(Diagnostics::failed(tr("Couldn’t open %1. %2").arg(label, status == 413 ? tr("It's over 32 MB.") : Artifacts::failureWords(status, body, false))));
            if ((status == 404 || status == 400) && !m_unavailable.contains(key)) {
                m_unavailable.insert(key);
                rebuild();
            }
            return;
        }
        // A file that opens is available again.
        if (m_unavailable.remove(key))
            rebuild();
        if (text) {
            m_text = {{"key", key}, {"name", label}, {"path", value}, {"body", QString::fromUtf8(body)},
                      {"markdown", QStringList{"md", "markdown", "mdx"}.contains(label.section(QLatin1Char('.'), -1).toLower())}};
            if (Sheets::isSheet(label))
                m_text.insert("sheet", Sheets::view(QString::fromUtf8(body), label));
            emit textChanged();
            return;
        }
        if (Workbook::isWorkbook(label) && body.size() <= Workbook::MaxBytes) {
            const QVariantMap book = Workbook::read(body);
            if (book.contains("sheets")) {
                const QVariantList sheets = book.value("sheets").toList();
                m_text = {{"key", key}, {"name", label}, {"path", value}, {"body", QString()}, {"markdown", false},
                          {"workbook", sheets}, {"sheet", sheets.first()}};
                emit textChanged();
                return;
            }
            // Refused (damaged, encrypted, too big): said, and the file opens in its own app.
            emit notice(book.value("error").toString());
        }
        const QString base = m_downloads.isEmpty()
                                 ? QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation) + QStringLiteral("/lookout/artifacts")
                                 : m_downloads;
        const QString folder = base + QLatin1Char('/') + QString::fromLatin1(QCryptographicHash::hash(key.toUtf8(), QCryptographicHash::Sha1).toHex());
        QDir().mkpath(folder);
        const QString file = folder + QLatin1Char('/') + Attachments::safeName(label);
        QSaveFile out(file);
        if (!out.open(QIODevice::WriteOnly) || out.write(body) != body.size() || !out.commit()) {
            emit notice(Diagnostics::failed(tr("Couldn’t open %1. %2").arg(label, out.errorString())));
            return;
        }
        QFile::setPermissions(file, QFile::ReadOwner | QFile::WriteOwner);
        const QUrl url = QUrl::fromLocalFile(file);
        if (m_opener)
            m_opener(url);
        else
            QDesktopServices::openUrl(url);
    });
}

void ArtifactsPage::closeText() {
    if (m_text.isEmpty())
        return;
    m_text.clear();
    emit textChanged();
}

QVariantMap ArtifactsPage::recordInfo(const QString &key) const {
    const Artifacts::Record *r = record(key);
    if (!r)
        return {};
    return {{"kind", Artifacts::kindName(r->kind)}, {"value", r->value}, {"label", r->label},
            {"profile", r->profile.isEmpty() ? QStringLiteral("default") : r->profile}, {"sessionId", r->sessionId},
            {"sessionTitle", r->sessionTitle}};
}

QJsonArray ArtifactsPage::hiddenDocument() const {
    QStringList keys(m_hidden.cbegin(), m_hidden.cend());
    keys.sort();
    // The newest 400, as HQ keeps on the gateway.
    return QJsonArray::fromStringList(keys.mid(qMax(0, int(keys.size()) - 400)));
}

void ArtifactsPage::adoptHidden(const QJsonArray &keys) {
    bool added = false;
    for (const QJsonValue &v : keys)
        if (v.isString() && !v.toString().isEmpty() && !m_hidden.contains(v.toString())) {
            m_hidden.insert(v.toString());
            added = true;
        }
    if (!added)
        return;
    saveHidden();
    rebuild();
}
