// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "deviceaccess.h"

#include "gatewayclient.h"

#include <QBuffer>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusInterface>
#include <QDBusReply>
#include <QDBusVariant>
#include <QDirIterator>
#include <QFileInfo>
#include <QImage>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QSettings>
#include <QStandardPaths>
#include <QSysInfo>
#include <QTimeZone>
#include <QUrl>
#include <QUrlQuery>

#include <algorithm>

namespace {
struct Words {
    Q_DECLARE_TR_FUNCTIONS(DeviceAccess)
};
const QStringList Days{"mon", "tue", "wed", "thu", "fri", "sat", "sun"};
QString randomId(const QString &prefix) {
    return prefix + QString::number(QRandomGenerator::global()->generate(), 16).rightJustified(8, QLatin1Char('0'));
}
} // namespace

namespace DeviceAccess {

const QList<std::pair<QString, QStringList>> &kinds() {
    static const QList<std::pair<QString, QStringList>> all{{"music", {"nowPlaying", "control"}},
                                                            {"alarms", {"set"}},
                                                            {"photos", {"find", "send"}},
                                                            {"drafts", {"email"}}};
    return all;
}

QJsonObject accessJson(const Shares &shares) {
    QJsonObject out;
    for (const auto &[kind, keys] : kinds()) {
        QJsonObject on;
        for (const QString &key : keys)
            if (shares.value(kind).contains(key))
                on.insert(key, true);
        if (!on.isEmpty())
            out.insert(kind, on);
    }
    return out;
}

QString kindOf(const QString &op) {
    return op.section(QLatin1Char('.'), 0, 0);
}

bool allows(const Shares &shares, const QString &op) {
    static const QHash<QString, QStringList> needs{{"music.now", {"nowPlaying"}}, {"music.control", {"control"}},
                                                   {"alarms.set", {"set"}}, {"alarms.timer", {"set"}},
                                                   {"alarms.list", {"set"}}, {"alarms.cancel", {"set"}},
                                                   {"photos.search", {"find"}}, {"photos.get", {"send"}},
                                                   {"drafts.create", {"email"}}};
    if (!needs.contains(op))
        return false;
    for (const QString &key : needs.value(op))
        if (shares.value(kindOf(op)).contains(key))
            return true;
    return false;
}

QString stamp(const QDateTime &at) {
    return at.toOffsetFromUtc(at.offsetFromUtc()).toString(Qt::ISODate);
}

std::optional<std::pair<int, int>> alarmTime(const QString &text) {
    static const QRegularExpression time(QStringLiteral("^(\\d{1,2}):(\\d{2})$"));
    const auto m = time.match(text.trimmed());
    if (!m.hasMatch())
        return std::nullopt;
    const int hour = m.captured(1).toInt(), minute = m.captured(2).toInt();
    if (hour > 23 || minute > 59)
        return std::nullopt;
    return std::pair{hour, minute};
}

std::optional<QStringList> repeatDays(const QString &word) {
    const QString w = word.trimmed().toLower();
    if (w == QLatin1String("daily") || w == QLatin1String("everyday") || w == QLatin1String("every day"))
        return Days;
    if (w == QLatin1String("weekdays") || w == QLatin1String("weekday"))
        return QStringList{"mon", "tue", "wed", "thu", "fri"};
    if (w == QLatin1String("weekends") || w == QLatin1String("weekend"))
        return QStringList{"sat", "sun"};
    static const QHash<QString, QString> names{{"mon", "mon"}, {"monday", "mon"}, {"tue", "tue"}, {"tues", "tue"},
                                               {"tuesday", "tue"}, {"wed", "wed"}, {"weds", "wed"}, {"wednesday", "wed"},
                                               {"thu", "thu"}, {"thur", "thu"}, {"thurs", "thu"}, {"thursday", "thu"},
                                               {"fri", "fri"}, {"friday", "fri"}, {"sat", "sat"}, {"saturday", "sat"},
                                               {"sun", "sun"}, {"sunday", "sun"}};
    if (names.contains(w))
        return QStringList{names.value(w)};
    return std::nullopt;
}

QDateTime nextFire(int hour, int minute, const QStringList &days, const QDateTime &now) {
    for (int add = 0; add <= 7; ++add) {
        const QDate date = now.date().addDays(add);
        if (!days.isEmpty() && !days.contains(Days.at(date.dayOfWeek() - 1)))
            continue;
        QDateTime at = now; // keeps now's own kind of time (local, UTC or a zone), which QDateTime compares by
        at.setDate(date);
        at.setTime(QTime(hour, minute));
        if (at > now)
            return at;
    }
    return {};
}

QString mailto(const Draft &d) {
    QUrl url;
    url.setScheme(QStringLiteral("mailto"));
    url.setPath(d.to);
    QUrlQuery query;
    if (!d.cc.isEmpty())
        query.addQueryItem(QStringLiteral("cc"), QString::fromLatin1(QUrl::toPercentEncoding(d.cc)));
    if (!d.subject.isEmpty())
        query.addQueryItem(QStringLiteral("subject"), QString::fromLatin1(QUrl::toPercentEncoding(d.subject)));
    query.addQueryItem(QStringLiteral("body"), QString::fromLatin1(QUrl::toPercentEncoding(d.body)));
    url.setQuery(query.toString(QUrl::FullyEncoded), QUrl::StrictMode);
    return url.toString(QUrl::FullyEncoded);
}

} // namespace DeviceAccess

namespace {
// What the desktop's players (MPRIS) say is playing, and Play, Pause, Next and Previous on the one in front.
QString frontPlayer() {
    QDBusConnectionInterface *bus = QDBusConnection::sessionBus().interface();
    if (!bus)
        return {};
    QString first;
    for (const QString &name : bus->registeredServiceNames().value()) {
        if (!name.startsWith(QLatin1String("org.mpris.MediaPlayer2.")))
            continue;
        if (first.isEmpty())
            first = name;
        QDBusInterface props(name, QStringLiteral("/org/mpris/MediaPlayer2"), QStringLiteral("org.freedesktop.DBus.Properties"));
        const QDBusReply<QDBusVariant> status = props.call(QStringLiteral("Get"), QStringLiteral("org.mpris.MediaPlayer2.Player"),
                                                           QStringLiteral("PlaybackStatus"));
        if (status.isValid() && status.value().variant().toString() == QLatin1String("Playing"))
            return name;
    }
    return first;
}
QJsonObject mprisNow() {
    const QString name = frontPlayer();
    if (name.isEmpty())
        return {};
    QDBusInterface props(name, QStringLiteral("/org/mpris/MediaPlayer2"), QStringLiteral("org.freedesktop.DBus.Properties"));
    const auto get = [&](const char *what) {
        const QDBusReply<QDBusVariant> reply = props.call(QStringLiteral("Get"), QStringLiteral("org.mpris.MediaPlayer2.Player"),
                                                          QString::fromLatin1(what));
        return reply.isValid() ? reply.value().variant() : QVariant();
    };
    const QString status = get("PlaybackStatus").toString().toLower();
    QJsonObject out{{"state", status.isEmpty() ? QStringLiteral("stopped") : status}};
    QVariantMap meta;
    const QVariant raw = get("Metadata");
    if (raw.canConvert<QDBusArgument>())
        raw.value<QDBusArgument>() >> meta;
    else
        meta = raw.toMap();
    const QString title = meta.value(QStringLiteral("xesam:title")).toString();
    if (!title.isEmpty()) {
        QJsonObject item{{"title", title}};
        if (const QString artist = meta.value(QStringLiteral("xesam:artist")).toStringList().join(QStringLiteral(", ")); !artist.isEmpty())
            item.insert("artist", artist);
        if (const QString album = meta.value(QStringLiteral("xesam:album")).toString(); !album.isEmpty())
            item.insert("album", album);
        if (const qlonglong length = meta.value(QStringLiteral("mpris:length")).toLongLong(); length > 0)
            item.insert("duration_s", double(length) / 1e6);
        if (const qlonglong at = get("Position").toLongLong(); at > 0)
            item.insert("position_s", double(at) / 1e6);
        out.insert("item", item);
    }
    return out;
}
bool mprisControl(const QString &action) {
    const QString name = frontPlayer();
    if (name.isEmpty())
        return false;
    static const QHash<QString, QString> methods{{"play", "Play"}, {"pause", "Pause"}, {"next", "Next"}, {"previous", "Previous"}};
    QDBusInterface player(name, QStringLiteral("/org/mpris/MediaPlayer2"), QStringLiteral("org.mpris.MediaPlayer2.Player"));
    return player.call(methods.value(action)).type() != QDBusMessage::ErrorMessage;
}
} // namespace

using namespace DeviceAccess;

DeviceAccessPage::DeviceAccessPage(GatewayClient *client, QObject *parent) : QObject(parent), m_client(client) {
    m_music = Music{mprisNow, mprisControl};
    m_pictures = QStandardPaths::writableLocation(QStandardPaths::PicturesLocation);
    m_pollTimer.setInterval(4000);
    connect(&m_pollTimer, &QTimer::timeout, this, &DeviceAccessPage::poll);
    m_alarmTimer.setInterval(1000);
    connect(&m_alarmTimer, &QTimer::timeout, this, &DeviceAccessPage::ringDue);
    load();
}

void DeviceAccessPage::load() {
    QSettings settings;
    m_deviceId = settings.value(QStringLiteral("deviceAccess/id")).toString();
    if (m_deviceId.isEmpty()) {
        m_deviceId = QStringLiteral("lookout-") + QString::fromLatin1(QCryptographicHash::hash(
            QByteArray::number(QRandomGenerator::global()->generate64()) + QSysInfo::machineUniqueId(), QCryptographicHash::Sha256).toHex().left(24));
        settings.setValue(QStringLiteral("deviceAccess/id"), m_deviceId);
    }
    const QJsonObject shares = QJsonDocument::fromJson(settings.value(QStringLiteral("deviceAccess/shares")).toByteArray()).object();
    m_shares.clear();
    for (const auto &[kind, keys] : kinds())
        for (const QString &key : keys)
            if (shares.value(kind).toObject().value(key).toBool())
                m_shares[kind].insert(key);
    m_alarms.clear();
    for (const QJsonValue &v : QJsonDocument::fromJson(settings.value(QStringLiteral("deviceAccess/alarms")).toByteArray()).array()) {
        const QJsonObject o = v.toObject();
        Alarm a{o.value("id").toString(), o.value("kind").toString(), o.value("label").toString(), o.value("time").toString(),
                o.value("repeat").toVariant().toStringList(), QDateTime::fromString(o.value("fires").toString(), Qt::ISODate)};
        if (!a.id.isEmpty() && a.fires.isValid())
            m_alarms.insert(a.id, a);
    }
    m_drafts.clear();
    for (const QJsonValue &v : QJsonDocument::fromJson(settings.value(QStringLiteral("deviceAccess/drafts")).toByteArray()).array()) {
        const QJsonObject o = v.toObject();
        m_drafts << Draft{o.value("id").toString(), o.value("to").toString(), o.value("cc").toString(), o.value("subject").toString(),
                          o.value("body").toString(), o.value("bot").toString(),
                          QDateTime::fromString(o.value("created").toString(), Qt::ISODate)};
    }
    if (!m_alarms.isEmpty())
        m_alarmTimer.start();
}

void DeviceAccessPage::save() {
    QSettings settings;
    settings.setValue(QStringLiteral("deviceAccess/shares"), QJsonDocument(accessJson(m_shares)).toJson(QJsonDocument::Compact));
    QJsonArray alarms;
    for (const Alarm &a : std::as_const(m_alarms))
        alarms.append(QJsonObject{{"id", a.id}, {"kind", a.kind}, {"label", a.label}, {"time", a.time},
                                  {"repeat", QJsonArray::fromStringList(a.repeat)}, {"fires", a.fires.toString(Qt::ISODate)}});
    settings.setValue(QStringLiteral("deviceAccess/alarms"), QJsonDocument(alarms).toJson(QJsonDocument::Compact));
    QJsonArray drafts;
    for (const Draft &d : std::as_const(m_drafts))
        drafts.append(QJsonObject{{"id", d.id}, {"to", d.to}, {"cc", d.cc}, {"subject", d.subject}, {"body", d.body}, {"bot", d.bot},
                                  {"created", d.created.toString(Qt::ISODate)}});
    settings.setValue(QStringLiteral("deviceAccess/drafts"), QJsonDocument(drafts).toJson(QJsonDocument::Compact));
}

bool DeviceAccessPage::anyShared() const {
    for (const auto &keys : m_shares)
        if (!keys.isEmpty())
            return true;
    return false;
}

QVariantList DeviceAccessPage::kindsView() const {
    const QHash<QString, QString> keyTitles{{"music.nowPlaying", Words::tr("What’s Playing")}, {"music.control", Words::tr("Play & Pause")},
                                            {"alarms.set", Words::tr("Set Alarms & Timers")}, {"photos.find", Words::tr("Find Photos")},
                                            {"photos.send", Words::tr("Send Photos")}, {"drafts.email", Words::tr("Email Drafts")}};
    QVariantList out;
    for (const auto &[kind, keys] : kinds()) {
        QVariantList scopes;
        for (const QString &key : keys)
            scopes << QVariantMap{{"key", key}, {"title", keyTitles.value(kind + QLatin1Char('.') + key)},
                                  {"on", m_shares.value(kind).contains(key)}};
        const QString title = kind == QLatin1String("music") ? Words::tr("Music")
                            : kind == QLatin1String("alarms") ? Words::tr("Alarms & Timers")
                            : kind == QLatin1String("photos") ? Words::tr("Photos") : Words::tr("Email Drafts");
        const QString about = kind == QLatin1String("music") ? Words::tr("Your bots can see what your music player is playing and, with Play & Pause, play, pause or skip.")
                            : kind == QLatin1String("alarms") ? Words::tr("Your bots can set alarms and timers that Lookout rings as notifications while it runs, and see or cancel only the ones they set.")
                            : kind == QLatin1String("photos") ? Words::tr("Your bots can find photos in your Pictures folder by date, and with Send Photos, get a copy of one to look at. They never get the whole folder.")
                            : Words::tr("Your bots can write an email for you. It waits here as a draft: nothing is sent until you open it in your mail app and send it.");
        out << QVariantMap{{"kind", kind}, {"title", title}, {"about", about}, {"scopes", scopes}};
    }
    return out;
}

QVariantList DeviceAccessPage::draftsView() const {
    QVariantList out;
    for (const Draft &d : m_drafts)
        out << QVariantMap{{"id", d.id}, {"to", d.to}, {"subject", d.subject}, {"body", d.body},
                           {"title", Words::tr("%1 wrote an email").arg(d.bot.isEmpty() ? QStringLiteral("Hermes") : d.bot)}};
    return out;
}

QVariantList DeviceAccessPage::alarmsView() const {
    QList<Alarm> all = m_alarms.values();
    std::sort(all.begin(), all.end(), [](const Alarm &a, const Alarm &b) { return a.fires < b.fires; });
    QVariantList out;
    for (const Alarm &a : all)
        out << QVariantMap{{"id", a.id}, {"label", a.label.isEmpty() ? (a.kind == QLatin1String("timer") ? Words::tr("Timer") : Words::tr("Alarm")) : a.label},
                           {"when", QLocale().toString(a.fires, QLocale::ShortFormat)}};
    return out;
}

void DeviceAccessPage::setSwitch(const QString &kind, const QString &key, bool on) {
    bool known = false;
    for (const auto &[k, keys] : kinds())
        known = known || (k == kind && keys.contains(key));
    if (!known || m_shares.value(kind).contains(key) == on)
        return;
    if (on)
        m_shares[kind].insert(key);
    else
        m_shares[kind].remove(key);
    save();
    emit changed();
    share();
}

void DeviceAccessPage::setAddOn(const QJsonObject &status) {
    const bool supported = status.value("deviceAccess").toBool() && status.value("deviceAccessKinds").toBool();
    if (supported == m_supported)
        return; // read again as each chat opens: nothing new to tell the gateway
    m_supported = supported;
    m_shared = false;
    emit changed();
    share();
}

void DeviceAccessPage::reset() {
    ++m_generation;
    m_putting = false;
    m_dirty = false;
    m_pollTimer.stop();
    m_answering.clear();
    m_answeredOrder.clear();
    m_shared = false;
    if (m_supported) {
        m_supported = false;
        emit changed();
    }
}

void DeviceAccessPage::share() {
    if (!m_supported)
        return;
    // A computer that shares nothing, and never did here, isn't put on the gateway at all.
    if (!anyShared() && !m_shared) {
        m_pollTimer.stop();
        return;
    }
    if (m_putting) {
        m_dirty = true;
        return;
    }
    m_putting = true;
    m_dirty = false;
    const QJsonObject body{{"access", accessJson(m_shares)}, {"name", QSysInfo::machineHostName().left(80)}, {"platform", "linux"}};
    const int generation = m_generation;
    m_client->send("PUT", Route + m_deviceId, {}, body,
                   [this, generation](int status, const QByteArray &) {
        if (generation != m_generation)
            return;
        m_putting = false;
        if (m_dirty) {
            share();
            return;
        }
        if (status != 200)
            return;
        m_shared = true;
        if (anyShared()) {
            m_pollTimer.start();
            poll();
        } else {
            m_pollTimer.stop();
        }
    });
}

void DeviceAccessPage::poll() {
    if (!m_supported || !anyShared())
        return;
    const int generation = m_generation;
    m_client->post(Route + m_deviceId + QStringLiteral("/pending"), {}, QJsonObject{}, [this, generation](int status, const QByteArray &body) {
        if (generation != m_generation || status != 200)
            return;
        for (const QJsonValue &value : QJsonDocument::fromJson(body).object().value("requests").toArray()) {
            const QJsonObject request = value.toObject();
            const QString id = request.value("id").toString();
            if (id.isEmpty() || m_answering.contains(id))
                continue;
            m_answering.insert(id);
            m_answeredOrder << id;
            while (m_answeredOrder.size() > 500)
                m_answering.remove(m_answeredOrder.takeFirst());
            const Answer a = answer(request);
            log(request.value("op").toString() + QStringLiteral(" · ") + a.status);
            const auto finish = [this, id, a, generation] {
                if (generation != m_generation)
                    return;
                m_client->post(Route + m_deviceId + QStringLiteral("/results/") + id, {},
                               QJsonObject{{"status", a.status}, {"result", a.result}, {"error", a.error.left(300)}},
                               [](int, const QByteArray &) {});
            };
            if (a.file.isEmpty()) {
                finish();
                continue;
            }
            m_client->post(Route + m_deviceId + QStringLiteral("/files/") + id, {},
                           QJsonObject{{"type", a.fileType}, {"name", a.fileName}, {"data", QString::fromLatin1(a.file.toBase64())}},
                           [finish](int, const QByteArray &) { finish(); });
        }
    });
}

void DeviceAccessPage::log(const QString &line) {
    m_recent.prepend(QLocale().toString(m_now().time(), QLocale::ShortFormat) + QStringLiteral(" · ") + line);
    while (m_recent.size() > 50)
        m_recent.removeLast();
    emit changed();
}

Answer DeviceAccessPage::answer(const QJsonObject &request) {
    const QString op = request.value("op").toString();
    const QJsonObject args = request.value("args").toObject();
    static const QSet<QString> known{"music.now", "music.control", "alarms.set", "alarms.timer", "alarms.list", "alarms.cancel",
                                     "photos.search", "photos.get", "drafts.create"};
    if (!known.contains(op))
        return Answer::unavailable(Words::tr("That isn’t available on this computer."));
    if (!allows(m_shares, op))
        return Answer::unavailable(Words::tr("That sharing is off on this computer."));
    const QString kind = kindOf(op);
    if (kind == QLatin1String("music"))
        return music(op, args);
    if (kind == QLatin1String("alarms"))
        return alarms(op, args);
    if (kind == QLatin1String("photos"))
        return photos(op, args);
    return draft(args, request.value("profile").toString());
}

Answer DeviceAccessPage::music(const QString &op, const QJsonObject &args) {
    if (op == QLatin1String("music.control")) {
        const QString action = args.value("action").toString().toLower();
        if (!QStringList{"play", "pause", "next", "previous"}.contains(action))
            return Answer::failed(Words::tr("“action” must be play, pause, next or previous."));
        if (!args.value("query").toString().trimmed().isEmpty())
            return Answer::unavailable(Words::tr("This computer can play, pause or skip what the player has, but can’t look something up to play."));
        if (!m_music.control || !m_music.control(action))
            return Answer::unavailable(Words::tr("No music player is open on this computer."));
    }
    QJsonObject now = m_music.now ? m_music.now() : QJsonObject();
    if (now.isEmpty())
        now = QJsonObject{{"state", "stopped"}};
    return Answer::done(now);
}

Answer DeviceAccessPage::alarms(const QString &op, const QJsonObject &args) {
    const QDateTime now = m_now();
    if (op == QLatin1String("alarms.set")) {
        const auto time = alarmTime(args.value("time").toString());
        if (!time)
            return Answer::failed(Words::tr("Give the time as \"HH:MM\", 24-hour."));
        QStringList days, unknown;
        const QJsonValue repeat = args.value("repeat");
        const QStringList words = repeat.isArray() ? repeat.toVariant().toStringList() : repeat.isString() ? QStringList{repeat.toString()} : QStringList();
        for (const QString &w : words) {
            if (const auto d = repeatDays(w))
                for (const QString &day : *d)
                    if (!days.contains(day))
                        days << day;
            else
                unknown << w.left(20);
        }
        if (!unknown.isEmpty())
            return Answer::failed(Words::tr("These aren’t days: %1.").arg(unknown.join(QStringLiteral(", "))));
        QStringList ordered;
        for (const QString &d : Days)
            if (days.contains(d))
                ordered << d;
        Alarm a{randomId(QStringLiteral("a-")), QStringLiteral("alarm"), args.value("label").toString().left(60),
                QStringLiteral("%1:%2").arg(time->first, 2, 10, QLatin1Char('0')).arg(time->second, 2, 10, QLatin1Char('0')),
                ordered, nextFire(time->first, time->second, ordered, now)};
        m_alarms.insert(a.id, a);
        save();
        m_alarmTimer.start();
        emit changed();
        return Answer::done({{"alarm", QJsonObject{{"id", a.id}, {"time", a.time}, {"label", a.label},
                                                   {"repeat", QJsonArray::fromStringList(a.repeat)}, {"next", stamp(a.fires)}}}});
    }
    if (op == QLatin1String("alarms.timer")) {
        const double seconds = args.value("seconds").toDouble();
        if (!args.value("seconds").isDouble() || seconds < 1 || seconds > 86400)
            return Answer::failed(Words::tr("Say how long the timer runs, in seconds (up to a day)."));
        Alarm a{randomId(QStringLiteral("t-")), QStringLiteral("timer"), args.value("label").toString().left(60), {}, {},
                now.addSecs(qint64(seconds))};
        m_alarms.insert(a.id, a);
        save();
        m_alarmTimer.start();
        emit changed();
        return Answer::done({{"timer", QJsonObject{{"id", a.id}, {"label", a.label}, {"ends", stamp(a.fires)}}}});
    }
    if (op == QLatin1String("alarms.cancel")) {
        if (!m_alarms.remove(args.value("id").toString()))
            return Answer::failed(Words::tr("No alarm or timer set here has that id."));
        save();
        emit changed();
        return Answer::done({{"cancelled", args.value("id").toString()}});
    }
    QJsonArray items;
    for (const Alarm &a : std::as_const(m_alarms)) {
        QJsonObject item{{"id", a.id}, {"kind", a.kind}, {"label", a.label}, {"state", "scheduled"}};
        if (a.kind == QLatin1String("alarm"))
            item.insert("time", a.time);
        else
            item.insert("ends", stamp(a.fires));
        if (!a.repeat.isEmpty())
            item.insert("repeat", QJsonArray::fromStringList(a.repeat));
        items.append(item);
    }
    return Answer::done({{"alarms", items}, {"count", items.size()}});
}

void DeviceAccessPage::ringDue() {
    const QDateTime now = m_now();
    bool changedAny = false;
    for (auto it = m_alarms.begin(); it != m_alarms.end();) {
        if (it->fires > now) {
            ++it;
            continue;
        }
        const bool timer = it->kind == QLatin1String("timer");
        if (m_ring)
            m_ring(timer ? Words::tr("Timer done") : Words::tr("Alarm, %1").arg(it->time),
                   it->label.isEmpty() ? Words::tr("Set by a bot.") : it->label);
        changedAny = true;
        if (!timer && !it->repeat.isEmpty()) {
            const auto time = alarmTime(it->time);
            it->fires = time ? nextFire(time->first, time->second, it->repeat, now) : QDateTime();
            if (it->fires.isValid()) {
                ++it;
                continue;
            }
        }
        it = m_alarms.erase(it);
    }
    if (m_alarms.isEmpty())
        m_alarmTimer.stop();
    if (changedAny) {
        save();
        emit changed();
    }
}

Answer DeviceAccessPage::photos(const QString &op, const QJsonObject &args) {
    if (m_pictures.isEmpty() || !QFileInfo(m_pictures).isDir())
        return Answer::unavailable(Words::tr("This computer has no Pictures folder."));
    const auto day = [](const QString &text, bool end) -> QDateTime {
        const QString t = text.trimmed();
        if (t.isEmpty())
            return {};
        QDateTime at = QDateTime::fromString(t, Qt::ISODate);
        if (!at.isValid()) {
            const QDate d = QDate::fromString(t, Qt::ISODate);
            if (!d.isValid())
                return {};
            at = QDateTime(d, end ? QTime(23, 59, 59) : QTime(0, 0));
        }
        return at;
    };
    const auto scan = [this](const std::function<bool(const QFileInfo &)> &keep) {
        QList<QFileInfo> found;
        QDirIterator it(m_pictures, {"*.jpg", "*.jpeg", "*.png", "*.webp", "*.JPG", "*.JPEG", "*.PNG"}, QDir::Files,
                        QDirIterator::Subdirectories);
        int seen = 0;
        while (it.hasNext() && seen < 20000) {
            it.next();
            ++seen;
            if (keep(it.fileInfo()))
                found << it.fileInfo();
        }
        return found;
    };
    const auto idOf = [](const QString &path) {
        return QStringLiteral("p-") + QString::fromLatin1(QCryptographicHash::hash(path.toUtf8(), QCryptographicHash::Sha1).toHex().left(16));
    };
    const auto takenAt = [](const QFileInfo &f) { return f.birthTime().isValid() ? f.birthTime() : f.lastModified(); };
    const auto wire = [&](const QFileInfo &f) {
        const QSize size = QImageReader(f.filePath()).size();
        return QJsonObject{{"id", idOf(f.filePath())}, {"kind", "photo"}, {"width", size.width()}, {"height", size.height()},
                           {"favorite", false}, {"date", stamp(takenAt(f))}};
    };
    if (op == QLatin1String("photos.search")) {
        if (args.value("media").toString() == QLatin1String("video"))
            return Answer::done({{"photos", QJsonArray()}, {"count", 0}});
        const QDateTime start = day(args.value("start").toString(), false), end = day(args.value("end").toString(), true);
        QList<QFileInfo> found = scan([&](const QFileInfo &f) {
            const QDateTime at = takenAt(f);
            return (!start.isValid() || at >= start) && (!end.isValid() || at <= end);
        });
        std::sort(found.begin(), found.end(), [&](const QFileInfo &a, const QFileInfo &b) { return takenAt(a) > takenAt(b); });
        const int limit = std::clamp(args.value("limit").toInt(10), 1, 10);
        QJsonArray items;
        for (int i = 0; i < found.size() && i < limit; ++i) {
            m_photoPaths.insert(idOf(found.at(i).filePath()), found.at(i).filePath());
            items.append(wire(found.at(i)));
        }
        QJsonObject result{{"photos", items}, {"count", items.size()}};
        if (found.size() > limit)
            result.insert("more", true);
        if (args.contains("near") || args.value("favorites").toBool())
            result.insert("note", Words::tr("This computer doesn’t know where photos were taken or which are favorites, so those were left out of the search."));
        return Answer::done(result);
    }
    const QString id = args.value("id").toString();
    QString path = m_photoPaths.value(id);
    if (path.isEmpty())
        for (const QFileInfo &f : scan([&](const QFileInfo &f) { return idOf(f.filePath()) == id; }))
            path = f.filePath();
    if (path.isEmpty())
        return Answer::failed(Words::tr("That photo can’t be found."));
    QImageReader reader(path);
    reader.setAutoTransform(true);
    const int maxPixels = std::clamp(args.value("max_pixels").toInt(2048), 256, 4096);
    QSize size = reader.size();
    if (size.isValid() && std::max(size.width(), size.height()) > maxPixels) {
        size.scale(maxPixels, maxPixels, Qt::KeepAspectRatio);
        reader.setScaledSize(size);
    }
    QImage image = reader.read();
    if (image.isNull())
        return Answer::failed(Words::tr("That photo couldn’t be opened."));
    QByteArray data;
    for (int quality = 85; quality >= 40; quality -= 15) {
        data.clear();
        QBuffer buffer(&data);
        buffer.open(QIODevice::WriteOnly);
        image.save(&buffer, "JPEG", quality);
        if (data.size() <= 3 * 1024 * 1024)
            break;
    }
    Answer a = Answer::done({{"photo", wire(QFileInfo(path))}});
    a.file = data;
    a.fileType = QStringLiteral("image/jpeg");
    a.fileName = QFileInfo(path).completeBaseName().left(100) + QStringLiteral(".jpg");
    return a;
}

Answer DeviceAccessPage::draft(const QJsonObject &args, const QString &bot) {
    if (args.value("kind").toString() == QLatin1String("text"))
        return Answer::unavailable(Words::tr("Text message drafts aren’t available on this computer."));
    const auto list = [](const QJsonValue &v) {
        QStringList out;
        for (const QString &s : v.isArray() ? v.toVariant().toStringList() : QStringList{v.toString()})
            if (!s.trimmed().isEmpty())
                out << s.trimmed();
        return out.mid(0, 20).join(QStringLiteral(", "));
    };
    const QString to = list(args.value("to")), body = args.value("body").toString().left(10000);
    if (to.isEmpty() || body.trimmed().isEmpty())
        return Answer::failed(Words::tr("That draft needs someone to send it to and words to send."));
    Draft d{randomId(QStringLiteral("d-")), to, list(args.value("cc")), args.value("subject").toString().left(200), body,
            bot.isEmpty() || bot == QLatin1String("default") ? QStringLiteral("Hermes") : bot, m_now()};
    m_drafts.prepend(d);
    while (m_drafts.size() > 20)
        m_drafts.removeLast();
    save();
    emit changed();
    if (m_ring)
        m_ring(Words::tr("%1 wrote an email").arg(d.bot), Words::tr("To %1: %2").arg(d.to.section(QLatin1Char(','), 0, 0), body.left(80)));
    return Answer::done({{"draft", "waiting"}, {"kind", "email"},
                         {"note", "The draft is waiting in Lookout on the user's computer; nothing is sent until they open it in "
                                  "their mail app and send it."}});
}

void DeviceAccessPage::openDraft(const QString &id) {
    for (const Draft &d : std::as_const(m_drafts))
        if (d.id == id && m_open)
            m_open(mailto(d));
}

void DeviceAccessPage::removeDraft(const QString &id) {
    const auto before = m_drafts.size();
    m_drafts.erase(std::remove_if(m_drafts.begin(), m_drafts.end(), [&](const Draft &d) { return d.id == id; }), m_drafts.end());
    if (m_drafts.size() != before) {
        save();
        emit changed();
    }
}

void DeviceAccessPage::cancelAlarm(const QString &id) {
    if (m_alarms.remove(id)) {
        save();
        emit changed();
    }
}
