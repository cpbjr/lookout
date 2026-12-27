// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "jobs.h"

#include <QRegularExpression>
#include <QSet>
#include <cmath>

namespace Jobs {

namespace {

const QStringList Days{"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"};
const QStringList ShortDays{"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
const QStringList ShortMonths{"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
constexpr qint64 GraceSeconds = 15 * 60; // the scheduler's grace before a run is overdue

QString str(const QJsonObject &o, const char *key) {
    const QJsonValue v = o.value(QLatin1String(key));
    return v.isString() ? v.toString() : QString();
}

// A Postgres-ish id or name may come as a number.
QString pg(const QJsonObject &o, const char *key) {
    const QJsonValue v = o.value(QLatin1String(key));
    if (v.isString())
        return v.toString();
    if (v.isDouble())
        return QString::number(qint64(v.toDouble()));
    return {};
}

double seconds(const QJsonValue &v) {
    if (v.isDouble())
        return v.toDouble() > 1e11 ? v.toDouble() / 1000 : v.toDouble();
    if (v.isString()) {
        const QDateTime at = parseDate(v.toString(), QTimeZone::utc());
        return at.isValid() ? at.toMSecsSinceEpoch() / 1000.0 : 0;
    }
    return 0;
}

std::optional<int> integer(const QString &value) {
    static const QRegularExpression digits(QStringLiteral("^\\d+$"));
    if (!digits.match(value).hasMatch())
        return std::nullopt;
    bool ok = false;
    const int n = value.toInt(&ok);
    return ok ? std::optional<int>(n) : std::nullopt;
}

QStringList fields(const QString &expr) {
    return expr.trimmed().split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
}

QString cap(const QString &s) { return s.isEmpty() ? s : s.at(0).toUpper() + s.mid(1); }

QString list(const QStringList &items) {
    if (items.size() <= 1)
        return items.join(QString());
    return items.mid(0, items.size() - 1).join(QStringLiteral(", ")) + QStringLiteral(" and ") + items.last();
}

QDateTime local(const QDateTime &at, const QTimeZone &zone) { return at.toTimeZone(zone); }

int daysFrom(const QDateTime &date, const QDateTime &now, const QTimeZone &zone) {
    return int(local(now, zone).date().daysTo(local(date, zone).date()));
}

int weekday(const QDateTime &at, const QTimeZone &zone) { return local(at, zone).date().dayOfWeek() % 7; }

QString monthDay(const QDateTime &at, const QTimeZone &zone, bool year) {
    const QDate d = local(at, zone).date();
    QString out = ShortMonths.at(d.month() - 1) + QLatin1Char(' ') + QString::number(d.day());
    return year ? out + QStringLiteral(", ") + QString::number(d.year()) : out;
}

bool sameYear(const QDateTime &a, const QDateTime &b, const QTimeZone &zone) {
    return local(a, zone).date().year() == local(b, zone).date().year();
}

// A wall-clock time in `zone`, moved on past a skipped hour as Calendar does.
QDateTime fromWall(const QDate &date, int hour, int minute, const QTimeZone &zone) {
    QDateTime at(date, QTime(hour, minute), zone);
    if (!at.isValid()) // an hour the clocks skipped: moved on by the gap
        at = date.startOfDay(zone).addSecs(hour * 3600 + minute * 60);
    return at;
}

QString dayField(const QString &field) {
    if (field == QLatin1String("*"))
        return QStringLiteral("");
    if (field == QLatin1String("1-5"))
        return QStringLiteral("weekdays");
    static const QRegularExpression weekend(QStringLiteral("^(0,6|6,0|6,7|7,6|6-7)$"));
    if (weekend.match(field).hasMatch())
        return QStringLiteral("weekends");
    static const QRegularExpression range(QStringLiteral("^(\\d)-(\\d)$"));
    const auto r = range.match(field);
    if (r.hasMatch())
        return ShortDays.at(r.captured(1).toInt() % 7) + QChar(0x2013) + ShortDays.at(r.captured(2).toInt() % 7);
    QList<int> values;
    for (const QString &part : field.split(QLatin1Char(','))) {
        const auto v = integer(part);
        if (!v || *v > 7)
            return QString(); // null
        values.append(*v);
    }
    if (values.size() == 1)
        return QStringLiteral("every ") + Days.at(values.first() % 7);
    QStringList names;
    for (int v : values)
        names.append(ShortDays.at(v % 7));
    return list(names);
}

bool dayFieldReadable(const QString &field) {
    if (field == QLatin1String("*") || field == QLatin1String("1-5"))
        return true;
    return !dayField(field).isEmpty();
}

std::optional<QSet<int>> cronField(const QString &text, int lo, int hi) {
    static const QRegularExpression part(QStringLiteral("^(\\*|(\\d+)(?:-(\\d+))?)(?:/(\\d+))?$"));
    QSet<int> allowed;
    for (const QString &piece : text.split(QLatin1Char(','))) {
        const auto m = part.match(piece);
        if (!m.hasMatch())
            return std::nullopt;
        const int step = m.captured(4).isEmpty() ? 1 : m.captured(4).toInt();
        const bool star = m.captured(1) == QLatin1String("*");
        const int from = star ? lo : m.captured(2).toInt();
        const int to = star ? hi : !m.captured(3).isEmpty() ? m.captured(3).toInt() : !m.captured(4).isEmpty() ? hi : from;
        if (step == 0 || from < lo || to > hi || from > to)
            return std::nullopt;
        for (int v = from; v <= to; v += step)
            allowed.insert(v);
    }
    return allowed;
}

std::optional<int> writtenOffset(const QString &iso) {
    static const QRegularExpression zone(QStringLiteral("(Z|([+-])(\\d{2}):?(\\d{2}))$"));
    const auto m = zone.match(iso);
    if (!m.hasMatch())
        return std::nullopt;
    if (m.captured(1) == QLatin1String("Z"))
        return 0;
    return (m.captured(2) == QLatin1String("-") ? -1 : 1) * (m.captured(3).toInt() * 60 + m.captured(4).toInt());
}

bool skippedRuns(const QString &expr, const QDateTime &now, const QDateTime &next, std::optional<int> offset,
                 const QTimeZone &zone) {
    QList<std::optional<int>> offsets;
    if (offset)
        offsets = {*offset, *offset - 60, *offset + 60};
    else
        offsets = {std::nullopt};
    for (const auto &o : offsets) {
        const QDateTime due = nextCronFire(expr, now, o, zone);
        if (!due.isValid() || due.secsTo(next) <= 3600)
            return false;
    }
    return true;
}

QString jobDay(const QDateTime &date, const QDateTime &now, const QTimeZone &zone) {
    const int d = daysFrom(date, now, zone);
    if (d == 0)
        return QStringLiteral("Today");
    if (d == 1)
        return QStringLiteral("Tomorrow");
    if (d > 1 && d < 7)
        return Days.at(weekday(date, zone));
    return dayDate(date, zone);
}

const QHash<QString, QString> &platformNames() {
    static const QHash<QString, QString> names{
        {"telegram", "Telegram"}, {"discord", "Discord"}, {"slack", "Slack"}, {"email", "Email"}, {"whatsapp", "WhatsApp"},
        {"signal", "Signal"}, {"matrix", "Matrix"}, {"sms", "SMS"}, {"homeassistant", "Home Assistant"},
        {"mattermost", "Mattermost"}, {"imessage", "iMessage"}, {"webhook", "Webhook"}, {"groupme", "GroupMe"},
        {"bluebubbles", "BlueBubbles"}, {"dingtalk", "DingTalk"}, {"wecom", "WeCom"}, {"wechat", "WeChat"}, {"qq", "QQ"},
        {"line", "LINE"}};
    return names;
}

QString titleCase(const QString &key) {
    QString spaced = key;
    spaced.replace(QRegularExpression(QStringLiteral("[_-]+")), QStringLiteral(" "));
    QString out;
    bool previousWord = false;
    for (const QChar ch : spaced) {
        const bool word = ch.isLetterOrNumber() || ch == QLatin1Char('_');
        out += !previousWord && word ? ch.toUpper() : ch;
        previousWord = word;
    }
    out.replace(QRegularExpression(QStringLiteral("\\bUrl\\b")), QStringLiteral("URL"));
    out.replace(QRegularExpression(QStringLiteral("\\bId\\b")), QStringLiteral("ID"));
    return out;
}

QString platformName(const QString &id) { return platformNames().value(id, titleCase(id)); }

QString known(const QString &value) {
    const QString text = value.trimmed();
    return text == QLatin1String("None") ? QString() : text;
}

QString unnamedChat(const QString &chat) {
    static const QRegularExpression number(QStringLiteral("^-?\\d+$"));
    if (!number.match(chat).hasMatch())
        return chat;
    static const QRegularExpression group(QStringLiteral("^-100\\d+$"));
    const QString kind = group.match(chat).hasMatch() ? QStringLiteral("group") : QStringLiteral("chat");
    QString shown = chat.size() <= 4 ? chat : QStringLiteral("…") + chat.right(4);
    if (chat.size() <= 4)
        shown.replace(QRegularExpression(QStringLiteral("^-100(?=\\d)")), QString());
    return kind + QLatin1Char(' ') + shown;
}

QString deliverTarget(const QString &target, const Origin &origin) {
    const QString value = target.trimmed();
    if (value.isEmpty())
        return {};
    if (value == QLatin1String("origin")) {
        QStringList parts{QStringLiteral("Where it was created")};
        if (!known(origin.platform).isEmpty())
            parts << platformName(known(origin.platform));
        if (!known(origin.chatName).isEmpty())
            parts << known(origin.chatName);
        return parts.join(QStringLiteral(" · "));
    }
    if (value == QLatin1String("local"))
        return QStringLiteral("Run History Only"); // the owner's words for it, editor and page alike (3x-jobs D-J8)
    if (value == QLatin1String("inbox"))
        return QStringLiteral("Inbox");
    const QStringList pieces = value.split(QLatin1Char(':'));
    const QString platform = pieces.value(0), chat = pieces.value(1), thread = pieces.value(2);
    if (value.startsWith(QLatin1String("bot-chat:")))
        return QStringLiteral("Bot Chat (") + (chat == QLatin1String("default") ? QStringLiteral("Hermes") : titleCase(chat)) + QLatin1Char(')');
    if (chat.isEmpty())
        return platformName(platform);
    const bool sameChat = known(origin.platform) == platform && known(origin.chatId) == chat;
    const QString name = sameChat && !known(origin.chatName).isEmpty() ? known(origin.chatName) : unnamedChat(chat);
    return platformName(platform) + QStringLiteral(" · ") + name + (thread.isEmpty() ? QString() : QStringLiteral(" (topic ") + thread + QLatin1Char(')'));
}

QString runPreview(const QString &text) {
    static const QRegularExpression injected(QStringLiteral("^\\s*\\[(?:IMPORTANT|SYSTEM|NOTE|CONTEXT|SCHEDULED|CRON)\\b[^\\]]*(?:\\]|$)\\s*"),
                                             QRegularExpression::CaseInsensitiveOption);
    QString value = text.trimmed(), previous;
    while (previous != value) {
        previous = value;
        value.remove(injected);
        value = value.trimmed();
    }
    return value;
}

} // namespace

QString Job::owner() const {
    if (!profile.isEmpty())
        return profile;
    if (!profileName.isEmpty())
        return profileName;
    return QStringLiteral("default");
}

std::optional<Job> jobFromJson(const QJsonValue &json) {
    const QJsonObject o = json.toObject();
    const QString id = pg(o, "id");
    if (id.isEmpty())
        return std::nullopt;
    Job job;
    job.id = id;
    job.name = str(o, "name");
    job.prompt = str(o, "prompt");
    job.script = str(o, "script");
    job.noAgent = o.value("no_agent").toBool();
    if (o.value("schedule").isObject()) {
        const QJsonObject s = o.value("schedule").toObject();
        job.hasSchedule = true;
        job.schedule = {str(s, "kind"), str(s, "expr"), str(s, "display"), str(s, "run_at")};
    }
    job.scheduleDisplay = str(o, "schedule_display");
    if (o.value("enabled").isBool())
        job.enabled = o.value("enabled").toBool();
    job.state = str(o, "state");
    job.nextRunAt = str(o, "next_run_at");
    job.lastRunAt = str(o, "last_run_at");
    job.lastStatus = str(o, "last_status");
    job.lastError = str(o, "last_error");
    job.deliver = str(o, "deliver");
    const QJsonObject origin = o.value("origin").toObject();
    job.origin = {pg(origin, "platform"), pg(origin, "chat_id"), pg(origin, "chat_name")};
    job.model = str(o, "model");
    job.provider = str(o, "provider");
    job.profile = str(o, "profile");
    job.profileName = str(o, "profile_name");
    const QJsonObject execution = o.value("latest_execution").toObject();
    job.latestRunStatus = str(execution, "status");
    job.latestRunClaimedAt = str(execution, "claimed_at");
    return job;
}

QList<Job> jobsFromJson(const QJsonValue &json) {
    const QJsonArray rows = json.isArray() ? json.toArray() : json.toObject().value("jobs").toArray();
    QList<Job> out;
    for (const QJsonValue &row : rows)
        if (auto job = jobFromJson(row))
            out.append(*job);
    return out;
}

std::optional<Run> runFromJson(const QJsonValue &json) {
    const QJsonObject o = json.toObject();
    const QString id = pg(o, "id");
    if (id.isEmpty())
        return std::nullopt;
    Run run;
    run.id = id;
    run.source = str(o, "source");
    run.title = str(o, "title");
    run.preview = str(o, "preview");
    run.messageCount = o.value("message_count").toInt();
    run.startedAt = seconds(o.value("started_at"));
    run.lastActive = seconds(o.value("last_active"));
    run.active = o.value("is_active").toBool();
    run.profile = str(o, "profile");
    return run;
}

QList<Run> runsFromJson(const QJsonValue &json) {
    const QJsonArray rows = json.isArray() ? json.toArray() : json.toObject().value("runs").toArray();
    QList<Run> out;
    for (const QJsonValue &row : rows)
        if (auto run = runFromJson(row))
            out.append(*run);
    return out;
}

QDateTime parseDate(const QString &iso, const QTimeZone &zone) {
    static const QRegularExpression pattern(QStringLiteral(
        "^(\\d{4})-(\\d{2})-(\\d{2})(?:[T ](\\d{2}):(\\d{2})(?::(\\d{2})(?:\\.(\\d+))?)?)?\\s*(Z|[+-]\\d{2}:?\\d{2})?$"));
    const auto m = pattern.match(iso.trimmed());
    if (!m.hasMatch())
        return {};
    const int y = m.captured(1).toInt(), mo = m.captured(2).toInt(), d = m.captured(3).toInt();
    const bool hasTime = !m.captured(4).isEmpty();
    const int h = m.captured(4).toInt(), mi = m.captured(5).toInt(), s = m.captured(6).toInt();
    if (mo < 1 || mo > 12 || d < 1 || d > 31 || h >= 24 || mi >= 60 || s >= 61)
        return {};
    const QDate date(y, mo, d);
    if (!date.isValid())
        return {};
    QTimeZone in = zone;
    if (!m.captured(8).isEmpty()) {
        const auto offset = writtenOffset(m.captured(8));
        in = QTimeZone(offset.value_or(0) * 60);
    } else if (!hasTime) {
        in = QTimeZone::utc();
    }
    QDateTime at = fromWall(date, h, mi, in).addSecs(qMin(s, 59));
    if (!m.captured(7).isEmpty())
        at = at.addMSecs(qint64(std::round(QStringLiteral("0.%1").arg(m.captured(7)).toDouble() * 1000)));
    return at;
}

QString clock(int hour, int minute) {
    const int h = ((hour % 24) + 24) % 24;
    const int twelve = h % 12 == 0 ? 12 : h % 12;
    return QStringLiteral("%1:%2 %3").arg(twelve).arg(minute, 2, 10, QLatin1Char('0')).arg(h < 12 ? "AM" : "PM");
}

QString clock(const QDateTime &at, const QTimeZone &zone) {
    const QTime t = local(at, zone).time();
    return clock(t.hour(), t.minute());
}

QString dayDate(const QDateTime &at, const QTimeZone &zone, bool year) {
    return ShortDays.at(weekday(at, zone)) + QStringLiteral(", ") + monthDay(at, zone, year);
}

QString describeCron(const QString &expr) {
    const QStringList parts = fields(expr);
    if (parts.size() != 5)
        return {};
    const QString minute = parts[0], hour = parts[1], dayOfMonth = parts[2], month = parts[3], dayOfWeek = parts[4];
    if (month != QLatin1String("*") || !dayFieldReadable(dayOfWeek))
        return {};
    const QString on = dayField(dayOfWeek);
    std::optional<int> dom;
    if (dayOfMonth != QLatin1String("*")) {
        dom = integer(dayOfMonth);
        if (!dom || !on.isEmpty())
            return {};
    }
    const QString when = dom ? QStringLiteral("monthly on day %1").arg(*dom) : on.isEmpty() ? QStringLiteral("every day") : on;
    const auto m = integer(minute);
    static const QRegularExpression everyRe(QStringLiteral("^\\*/(\\d+)$"));
    static const QRegularExpression rangeRe(QStringLiteral("^(\\d+)-(\\d+)$"));
    const auto everyMinutes = everyRe.match(minute);
    const auto everyHours = everyRe.match(hour);
    const auto hourRange = rangeRe.match(hour);
    QList<int> hours;
    bool allHours = true;
    for (const QString &h : hour.split(QLatin1Char(','))) {
        const auto v = integer(h);
        if (!v || *v > 23)
            allHours = false;
        else
            hours.append(*v);
    }
    if (m && allHours) {
        QStringList times;
        for (int h : hours)
            times << clock(h, *m);
        return cap(when) + QStringLiteral(" at ") + list(times);
    }
    const QString window = hourRange.hasMatch()
        ? QStringLiteral(", ") + clock(hourRange.captured(1).toInt(), 0) + QChar(0x2013) + clock(hourRange.captured(2).toInt(), 59)
        : QString();
    if (hour != QLatin1String("*") && !hourRange.hasMatch() && !everyHours.hasMatch())
        return {};
    const QString suffix = when == QLatin1String("every day") ? QString() : QStringLiteral(" (") + when + QLatin1Char(')');
    if (everyMinutes.hasMatch())
        return QStringLiteral("Every %1 minutes").arg(everyMinutes.captured(1)) + window + suffix;
    if (minute == QLatin1String("*"))
        return QStringLiteral("Every minute") + window + suffix;
    if (!m)
        return {};
    const QString mm = QStringLiteral("%1").arg(*m, 2, 10, QLatin1Char('0'));
    if (everyHours.hasMatch())
        return QStringLiteral("Every %1 hours at :%2").arg(everyHours.captured(1), mm) + suffix;
    return (*m == 0 ? QStringLiteral("Every hour, on the hour") : QStringLiteral("Every hour at :") + mm) + window + suffix;
}

static QString onceOn(const QDateTime &date, const QDateTime &now, const QTimeZone &zone) {
    return QStringLiteral("Once on ") + dayDate(date, zone, !sameYear(date, now, zone)) + QStringLiteral(" at ") + clock(date, zone);
}

QString describeSchedule(const QString &schedule, const QDateTime &now, const QTimeZone &zone) {
    const QString text = schedule.trimmed();
    static const QRegularExpression every(QStringLiteral("^every (\\d+)\\s*([mhd])$"), QRegularExpression::CaseInsensitiveOption);
    auto e = every.match(text);
    if (e.hasMatch()) {
        const QString unit = e.captured(2).toLower();
        const qint64 minutes = e.captured(1).toLongLong() * (unit == "h" ? 60 : unit == "d" ? 1440 : 1);
        if (minutes % 1440 == 0)
            return minutes == 1440 ? QStringLiteral("Every day") : QStringLiteral("Every %1 days").arg(minutes / 1440);
        if (minutes % 60 == 0)
            return minutes == 60 ? QStringLiteral("Every hour") : QStringLiteral("Every %1 hours").arg(minutes / 60);
        return QStringLiteral("Every %1 minutes").arg(minutes);
    }
    static const QRegularExpression once(QStringLiteral("^(?:once in )?(\\d+)\\s*([mhd])$"), QRegularExpression::CaseInsensitiveOption);
    auto o = once.match(text);
    if (o.hasMatch())
        return QStringLiteral("Once, %1%2 after it was set").arg(o.captured(1), o.captured(2).toLower());
    static const QRegularExpression isoStart(QStringLiteral("^\\d{4}-\\d{2}-\\d{2}T"));
    if (isoStart.match(text).hasMatch()) {
        const QDateTime date = parseDate(text, zone);
        if (date.isValid())
            return onceOn(date, now, zone);
    }
    static const QRegularExpression at(QStringLiteral("^once at (\\d{4})-(\\d{2})-(\\d{2})[ T](\\d{1,2}):(\\d{2})$"),
                                       QRegularExpression::CaseInsensitiveOption);
    auto a = at.match(text);
    if (a.hasMatch()) {
        const QDate date(a.captured(1).toInt(), a.captured(2).toInt(), a.captured(3).toInt());
        const int h = a.captured(4).toInt(), mi = a.captured(5).toInt();
        if (!date.isValid() || h >= 24 || mi >= 60)
            return {};
        return onceOn(fromWall(date, h, mi, zone), now, zone);
    }
    return describeCron(text);
}

static QString zoneLabel(const QString &offset) {
    static const QRegularExpression utc(QStringLiteral("^(Z|[+-]00:?00)$"));
    if (utc.match(offset).hasMatch())
        return QStringLiteral("UTC");
    static const QRegularExpression parts(QStringLiteral("^([+-])(\\d{2}):?(\\d{2})$"));
    const auto g = parts.match(offset);
    if (!g.hasMatch())
        return {};
    return QStringLiteral("UTC") + (g.captured(1) == "-" ? QString(QChar(0x2212)) : QStringLiteral("+"))
        + QString::number(g.captured(2).toInt()) + (g.captured(3) == "00" ? QString() : QStringLiteral(":") + g.captured(3));
}

QString localCronSchedule(const QString &expr, const QString &nextRunAt, const QTimeZone &zone) {
    const QStringList parts = fields(expr);
    if (parts.size() != 5 || parts[2] != QLatin1String("*") || parts[3] != QLatin1String("*"))
        return {};
    static const QRegularExpression written(QStringLiteral("T(\\d{2}):(\\d{2})(?::\\d{2}(?:\\.\\d+)?)?(Z|[+-]\\d{2}:?\\d{2})$"));
    const auto w = written.match(nextRunAt);
    const auto minute = integer(parts[0]), hour = integer(parts[1]);
    const QDateTime next = parseDate(nextRunAt, zone);
    if (!minute || !hour || !w.hasMatch() || !next.isValid())
        return {};
    if (w.captured(1).toInt() != *hour || w.captured(2).toInt() != *minute)
        return {};
    const QTime t = local(next, zone).time();
    if (t.hour() == *hour && t.minute() == *minute)
        return {};
    const QString time = clock(t.hour(), t.minute());
    if (parts[4] == QLatin1String("*"))
        return QStringLiteral("Every day at ") + time;
    if (integer(parts[4]))
        return QStringLiteral("Every ") + Days.at(weekday(next, zone)) + QStringLiteral(" at ") + time;
    const QString said = describeCron(expr);
    if (said.isEmpty())
        return {};
    return (said + QLatin1Char(' ') + zoneLabel(w.captured(3))).trimmed();
}

QString scheduleWords(const Job &job, const QDateTime &now, const QTimeZone &zone) {
    const QString expr = !job.schedule.expr.isEmpty() ? job.schedule.expr : job.scheduleDisplay;
    const QString display = !job.scheduleDisplay.isEmpty() ? job.scheduleDisplay
        : !job.schedule.display.isEmpty() ? job.schedule.display
        : !job.schedule.expr.isEmpty() ? job.schedule.expr : QStringLiteral("—");
    const QString localWords = localCronSchedule(expr, job.nextRunAt, zone);
    if (!localWords.isEmpty())
        return localWords;
    if (!job.schedule.runAt.isEmpty()) {
        const QString once = describeSchedule(job.schedule.runAt, now, zone);
        if (!once.isEmpty())
            return once;
    }
    QString words = describeSchedule(expr, now, zone);
    if (words.isEmpty())
        words = describeSchedule(display, now, zone);
    return words.isEmpty() ? display : words;
}

QDateTime nextCronFire(const QString &expr, const QDateTime &after, std::optional<int> offsetMinutes, const QTimeZone &zone) {
    const QStringList parts = fields(expr);
    if (parts.size() != 5)
        return {};
    const auto minute = cronField(parts[0], 0, 59), hour = cronField(parts[1], 0, 23), dom = cronField(parts[2], 1, 31),
               month = cronField(parts[3], 1, 12), dow = cronField(parts[4], 0, 7);
    if (!minute || !hour || !dom || !month || !dow)
        return {};
    const bool either = parts[2] != QLatin1String("*") && parts[4] != QLatin1String("*");
    auto weekdayOk = [&](int day) { return dow->contains(day) || (day == 0 && dow->contains(7)); };
    const QTimeZone in = offsetMinutes ? QTimeZone(*offsetMinutes * 60) : zone;
    const QDate base = after.toTimeZone(in).date();
    for (int i = 0; i <= 366; ++i) {
        const QDate day = base.addDays(i);
        const int wd = day.dayOfWeek() % 7;
        const bool matches = month->contains(day.month())
            && (either ? dom->contains(day.day()) || weekdayOk(wd) : dom->contains(day.day()) && weekdayOk(wd));
        if (!matches)
            continue;
        for (int h = 0; h < 24; ++h) {
            if (!hour->contains(h))
                continue;
            for (int mi = 0; mi < 60; ++mi) {
                if (!minute->contains(mi))
                    continue;
                const QDateTime at = fromWall(day, h, mi, in);
                if (at > after)
                    return at;
            }
        }
    }
    return {};
}

QString nextWords(const Job &job, const QString &words, const QDateTime &now, const QTimeZone &zone) {
    const QString st = state(job);
    static const QRegularExpression onceWord(QStringLiteral("^Once\\b"));
    if (st == "paused" || st == "completed" || st == "disabled" || job.schedule.kind == "once" || onceWord.match(words).hasMatch())
        return {};
    const QDateTime next = parseDate(job.nextRunAt, zone);
    if (!next.isValid())
        return {};
    const qint64 late = next.secsTo(now);
    if (late > GraceSeconds)
        return QStringLiteral("Overdue");
    if (late >= 0)
        return QStringLiteral("Due now");
    static const QRegularExpression timeRe(QStringLiteral("\\b\\d{1,2}:\\d{2}\\s?[AP]M\\b"));
    QStringList times;
    for (auto it = timeRe.globalMatch(words); it.hasNext();)
        times << it.next().captured(0);
    const QString day = jobDay(next, now, zone);
    const QString time = clock(next, zone);
    QString when;
    if (times.size() == 1 && times.first() == time)
        when = day;
    else if (day == "Today")
        when = time;
    else {
        const QString lead = daysFrom(next, now, zone) >= 7 ? day + QLatin1Char(',') : day == "Tomorrow" ? day : ShortDays.at(weekday(next, zone));
        when = lead + QLatin1Char(' ') + time;
    }
    const QString kind = job.schedule.kind;
    const QString expr = kind == "cron" || (kind.isEmpty() && !job.schedule.expr.isEmpty()) ? job.schedule.expr : QString();
    if (!expr.isEmpty() && skippedRuns(expr, now, next, writtenOffset(job.nextRunAt), zone))
        return QStringLiteral("Skipped until ") + when;
    const qint64 ahead = now.secsTo(next);
    if (ahead < 3600)
        return QStringLiteral("Next in %1 min").arg(qMax<qint64>(1, qint64(std::round(ahead / 60.0))));
    if (when.startsWith("Today") || when.startsWith("Tomorrow"))
        when = when.at(0).toLower() + when.mid(1);
    return QStringLiteral("Next ") + when;
}

QString relativeDateTime(const QDateTime &at, const QDateTime &now, const QTimeZone &zone) {
    if (!at.isValid())
        return {};
    const QString time = clock(at, zone);
    const int days = daysFrom(at, now, zone);
    if (days == 0)
        return QStringLiteral("Today at ") + time;
    if (days == -1)
        return QStringLiteral("Yesterday at ") + time;
    if (days == 1)
        return QStringLiteral("Tomorrow at ") + time;
    if (std::abs(days) < 7)
        return ShortDays.at(weekday(at, zone)) + QStringLiteral(" at ") + time;
    return monthDay(at, zone, !sameYear(at, now, zone)) + QStringLiteral(" at ") + time;
}

static bool runIsOut(const Job &job) {
    const QString status = job.latestRunStatus.trimmed().toLower();
    if (status != "claimed" && status != "running")
        return false;
    const QDateTime last = parseDate(job.lastRunAt, QTimeZone::utc()), claimed = parseDate(job.latestRunClaimedAt, QTimeZone::utc());
    if (!last.isValid() || !claimed.isValid())
        return true;
    return last < claimed;
}

QString state(const Job &job) {
    const QString stored = job.state.trimmed();
    const QString st = !stored.isEmpty() ? stored : job.enabled == false ? QStringLiteral("disabled") : QStringLiteral("scheduled");
    if ((st == "scheduled" || st == "enabled") && runIsOut(job))
        return QStringLiteral("running");
    return st;
}

QString title(const Job &job) {
    auto clip = [](const QString &v) { return v.size() > 60 ? v.left(60) + QStringLiteral("…") : v; };
    if (!job.name.trimmed().isEmpty())
        return job.name.trimmed();
    if (!job.prompt.trimmed().isEmpty())
        return clip(job.prompt.trimmed());
    if (!job.script.trimmed().isEmpty())
        return clip(job.script.trimmed());
    return job.id.isEmpty() ? QStringLiteral("Cron job") : job.id;
}

QString humanTitle(const QString &name) {
    static const QRegularExpression slug(QStringLiteral("^[a-z0-9]+(?:[-_][a-z0-9]+)+$"));
    const QString text = name.trimmed();
    if (!slug.match(text).hasMatch())
        return name;
    static const QSet<QString> acronyms{"ai", "api", "ap", "ci", "cpu", "crm", "csv", "dm", "dns", "gpu", "http", "id", "ios",
                                        "json", "kpi", "llm", "mcp", "os", "pdf", "pr", "qa", "rss", "seo", "sms", "sql", "ssh",
                                        "tts", "ui", "url", "ux"};
    static const QHash<QString, QString> apple{{"ios", "iOS"}, {"macos", "macOS"}, {"iphone", "iPhone"}, {"ipad", "iPad"}};
    QStringList words;
    const QStringList pieces = text.split(QRegularExpression(QStringLiteral("[-_]")));
    for (int i = 0; i < pieces.size(); ++i) {
        const QString &word = pieces.at(i);
        if (apple.contains(word))
            words << apple.value(word);
        else if (acronyms.contains(word))
            words << word.toUpper();
        else
            words << (i == 0 ? cap(word) : word);
    }
    return words.join(QLatin1Char(' '));
}

bool lastRunFailed(const Job &job) {
    const QString st = job.state.trimmed().isEmpty() ? QStringLiteral("scheduled") : job.state.trimmed();
    if (st != "scheduled" && st != "enabled")
        return false;
    static const QRegularExpression failed(QStringLiteral("^(error|failed|fail)$"), QRegularExpression::CaseInsensitiveOption);
    return failed.match(job.lastStatus).hasMatch() || !job.lastError.isEmpty();
}

bool overdue(const Job &job, const QDateTime &now) {
    const QString st = state(job);
    if (st == "paused" || st == "completed" || st == "disabled")
        return false;
    const QDateTime next = parseDate(job.nextRunAt, QTimeZone::systemTimeZone());
    return next.isValid() && next.secsTo(now) > GraceSeconds;
}

bool scriptOnly(const Job &job) { return job.noAgent && !job.script.trimmed().isEmpty(); }

bool paused(const Job &job) {
    const QString st = state(job);
    return st == "paused" || st == "disabled" || job.enabled == false;
}

QString lastErrorSummary(const QString &lastError) {
    static const QRegularExpression prefix(QStringLiteral("^(?:[A-Za-z_][\\w.]*(?:Error|Exception)|Exception):\\s*"));
    static const QRegularExpression marker(QStringLiteral("^\\[[a-z_]+(?::[a-z_]+)?\\]\\s*"));
    static const QRegularExpression emoji(QStringLiteral("^(?:⚠️?|🛑|❌|🚫)\\s*"));
    QString text = lastError.trimmed(), previous;
    while (previous != text) {
        previous = text;
        text.remove(marker);
        text.remove(emoji);
        text.remove(prefix);
        while (!text.isEmpty() && text.at(0).isSpace())
            text.remove(0, 1);
    }
    if (text.contains(QLatin1String("has no model configured"), Qt::CaseInsensitive))
        return QStringLiteral("No model is set for this job. Choose one in Edit Job.");
    static const QRegularExpression end(QStringLiteral("\\. |\\n"));
    const auto e = end.match(text);
    QString sentence = (e.hasMatch() ? text.left(e.capturedStart() + 1) : text).trimmed();
    return sentence.size() > 200 ? sentence.left(199).trimmed() + QStringLiteral("…") : sentence;
}

QString lastRunNote(const Job &job, const QDateTime &now, const QTimeZone &zone) {
    const QDateTime at = parseDate(job.lastRunAt, zone);
    if (!at.isValid())
        return {};
    static const QRegularExpression failedRe(QStringLiteral("^(error|failed|fail)$"));
    const bool failed = !job.lastError.isEmpty() || failedRe.match(job.lastStatus.toLower()).hasMatch();
    QString when = relativeDateTime(at, now, zone);
    if (when.startsWith("Today") || when.startsWith("Yesterday"))
        when = when.at(0).toLower() + when.mid(1);
    return QStringLiteral("Last ran ") + when + QStringLiteral(" · ") + (failed ? QStringLiteral("Failed") : QStringLiteral("OK"));
}

Section section(const Job &job, const QDateTime &now) {
    const QString st = state(job);
    if (st == "completed")
        return Section::Completed;
    if (st == "paused" || st == "disabled")
        return Section::Paused;
    if (st == "running")
        return Section::Running;
    if (st == "error" || lastRunFailed(job) || overdue(job, now))
        return Section::NeedsAttention;
    return Section::Scheduled;
}

QString sectionTitle(Section s) {
    switch (s) {
    case Section::NeedsAttention: return QStringLiteral("Needs Attention");
    case Section::Running: return QStringLiteral("Running");
    case Section::Scheduled: return QStringLiteral("Scheduled");
    case Section::Paused: return QStringLiteral("Paused");
    case Section::Completed: return QStringLiteral("Completed");
    }
    return {};
}

QString rowSubtitle(const Job &job, const QDateTime &now, const QTimeZone &zone) {
    const QString schedule = scheduleWords(job, now, zone);
    if (state(job) == "running")
        return schedule;
    const QString next = nextWords(job, schedule, now, zone);
    if (next == "Overdue" && !lastRunFailed(job))
        return schedule;
    return next.isEmpty() ? schedule : schedule + QStringLiteral(" · ") + next;
}

QString statusWord(const Job &job, const QDateTime &now) {
    Q_UNUSED(now);
    const QString st = state(job);
    if (st == "running")
        return QStringLiteral("Running");
    if (st == "completed")
        return QStringLiteral("Completed");
    if (st == "disabled")
        return QStringLiteral("Off");
    if (st == "paused")
        return QStringLiteral("Paused");
    if (lastRunFailed(job) || st == "error")
        return QStringLiteral("Last run failed");
    return QStringLiteral("Scheduled");
}

QString humanDeliver(const Job &job) {
    QStringList targets;
    for (const QString &t : job.deliver.split(QLatin1Char(',')))
        if (!t.trimmed().isEmpty())
            targets << t.trimmed();
    // Kept in Hermes beside another place says nothing more: every result is kept in its run history anyway.
    bool other = false;
    for (const QString &t : targets)
        other = other || t != "local";
    if (other)
        targets.removeAll(QStringLiteral("local"));
    QStringList said;
    for (const QString &t : targets)
        said << deliverTarget(t, job.origin);
    const QString joined = said.join(QStringLiteral(" + "));
    return joined.isEmpty() ? deliverTarget(QStringLiteral("local"), job.origin) : joined;
}

QPair<QString, QString> runNowCopy(const Job &job) {
    QStringList places;
    for (const QString &raw : job.deliver.split(QLatin1Char(','))) {
        const QString target = raw.trimmed();
        if (target.isEmpty() || target == "local")
            continue;
        if (target == "origin") {
            const QString platform = known(job.origin.platform), chat = known(job.origin.chatName);
            if (!chat.isEmpty() && !platform.isEmpty())
                places << chat + QStringLiteral(" on ") + platformName(platform);
            else
                places << (platform.isEmpty() ? QStringLiteral("the chat it came from")
                                              : QStringLiteral("the ") + platformName(platform) + QStringLiteral(" chat it came from"));
            continue;
        }
        const QStringList said = deliverTarget(target, job.origin).split(QStringLiteral(" · "));
        places << (said.size() > 1 ? said.at(1) + QStringLiteral(" on ") + said.at(0) : said.at(0));
    }
    const QString all = list(places);
    const QString lead = all.isEmpty() ? QStringLiteral("Its result is kept in its Run History.") : QStringLiteral("It delivers to ") + all + QLatin1Char('.');
    return {QStringLiteral("Run “%1” Now?").arg(humanTitle(title(job))), lead + QStringLiteral(" Its schedule does not change.")};
}

QPair<QString, QString> runLabel(const Run &run, const QTimeZone &zone) {
    const double s = run.startedAt > 0 ? run.startedAt : run.lastActive;
    QString heading = QStringLiteral("Scheduled run");
    if (s > 0) {
        const QDateTime at = QDateTime::fromMSecsSinceEpoch(qint64(s * 1000), zone);
        heading = dayDate(at, zone) + QStringLiteral(", ") + clock(at, zone);
    }
    if (run.source == "cron_output") {
        static const QRegularExpression statusRe(QStringLiteral("^([A-Z][A-Z ]+) · ([\\s\\S]*)$"));
        static const QRegularExpression failedHeading(QStringLiteral("^# [^\\n]*\\(FAILED\\)"));
        static const QRegularExpression errorName(QStringLiteral("^[A-Za-z_][\\w.]*(?:Error|Exception):\\s*"));
        QString status, rest;
        const auto m = statusRe.match(run.title);
        if (m.hasMatch()) {
            status = m.captured(1);
            rest = m.captured(2);
        } else {
            status = failedHeading.match(run.title).hasMatch() ? QStringLiteral("FAILED") : QStringLiteral("COMPLETED");
        }
        QString reason;
        if (status == "FAILED" && !rest.isEmpty() && !rest.startsWith(QLatin1Char('#'))) {
            reason = rest;
            reason.remove(errorName);
        }
        if (!status.isEmpty())
            status = status.left(1) + status.mid(1).toLower();
        QStringList parts;
        for (const QString &p : {status, reason})
            if (!p.isEmpty())
                parts << p;
        return {heading, parts.join(QStringLiteral(" · "))};
    }
    static const QRegularExpression autoTitle(QStringLiteral(
        " · (?:[A-Z][a-z]{2,8},? )?[A-Z][a-z]{2} \\d{1,2}(?:, \\d{4})?,? \\d{1,2}:\\d{2}(?:\\s?[AP]M)?$"));
    QString said;
    for (const QString &raw : {run.title, run.preview}) {
        const QString p = runPreview(raw);
        if (!p.isEmpty() && !autoTitle.match(p).hasMatch()) {
            said = p;
            break;
        }
    }
    const QString status = run.active ? QStringLiteral("Running")
        : run.messageCount > 0 ? QStringLiteral("%1 %2").arg(run.messageCount).arg(run.messageCount == 1 ? "message" : "messages")
                               : QString();
    QStringList parts;
    for (const QString &p : {status, said})
        if (!p.isEmpty())
            parts << p;
    return {heading, parts.join(QStringLiteral(" · "))};
}

QString runOpens(const Run &run) {
    if (run.source != "cron_output")
        return QStringLiteral("chat");
    const QStringList parts = run.id.split(QLatin1Char(':'));
    if (parts.size() >= 3 && parts.at(2) != "exec" && parts.at(2) != "latest")
        return QStringLiteral("document");
    return {};
}

Frequency frequencyOf(const QString &expr) {
    Frequency f;
    const QStringList parts = fields(expr);
    const auto custom = [&] {
        Frequency c;
        c.kind = QStringLiteral("custom");
        c.custom = expr.trimmed();
        return c;
    };
    if (parts.size() != 5 || parts[3] != QLatin1String("*"))
        return expr.trimmed().isEmpty() ? f : custom();
    const auto minute = integer(parts[0]);
    const auto hour = integer(parts[1]);
    if (parts[0] == QLatin1String("*/15") && parts[1] == QLatin1String("*") && parts[2] == QLatin1String("*") && parts[4] == QLatin1String("*")) {
        f.kind = QStringLiteral("quarter");
        return f;
    }
    if (minute && *minute < 60 && parts[1] == QLatin1String("*") && parts[2] == QLatin1String("*") && parts[4] == QLatin1String("*")) {
        f.kind = QStringLiteral("hourly");
        f.minute = *minute;
        return f;
    }
    if (!minute || !hour || *minute >= 60 || *hour >= 24)
        return custom();
    f.hour = *hour;
    f.minute = *minute;
    if (parts[2] != QLatin1String("*")) {
        const auto dom = integer(parts[2]);
        if (!dom || *dom < 1 || *dom > 31 || parts[4] != QLatin1String("*"))
            return custom();
        f.kind = QStringLiteral("monthly");
        f.dayOfMonth = *dom;
        return f;
    }
    if (parts[4] == QLatin1String("*")) {
        f.kind = QStringLiteral("daily");
        return f;
    }
    if (parts[4] == QLatin1String("1-5")) {
        f.kind = QStringLiteral("weekdays");
        return f;
    }
    QList<int> days;
    for (const QString &d : parts[4].split(QLatin1Char(','))) {
        const auto v = integer(d);
        if (!v || *v > 7)
            return custom();
        if (!days.contains(*v % 7))
            days.append(*v % 7);
    }
    std::sort(days.begin(), days.end());
    f.kind = QStringLiteral("weekly");
    f.days = days;
    return f;
}

QString scheduleFor(const Frequency &f) {
    const QString hm = QStringLiteral("%1 %2").arg(f.minute).arg(f.hour);
    if (f.kind == QLatin1String("daily"))
        return hm + QStringLiteral(" * * *");
    if (f.kind == QLatin1String("weekdays"))
        return hm + QStringLiteral(" * * 1-5");
    if (f.kind == QLatin1String("weekly")) {
        QList<int> days = f.days;
        std::sort(days.begin(), days.end());
        QStringList names;
        for (int d : days)
            names << QString::number(d);
        return names.isEmpty() ? QString() : hm + QStringLiteral(" * * ") + names.join(QLatin1Char(','));
    }
    if (f.kind == QLatin1String("monthly"))
        return hm + QStringLiteral(" %1 * *").arg(f.dayOfMonth);
    if (f.kind == QLatin1String("hourly"))
        return QStringLiteral("%1 * * * *").arg(f.minute);
    if (f.kind == QLatin1String("quarter"))
        return QStringLiteral("*/15 * * * *");
    return f.custom.trimmed();
}

QString frequencyWords(const Frequency &f) {
    const QString time = clock(f.hour, f.minute);
    if (f.kind == QLatin1String("daily"))
        return QStringLiteral("Every day at ") + time;
    if (f.kind == QLatin1String("weekdays"))
        return QStringLiteral("Weekdays at ") + time;
    if (f.kind == QLatin1String("weekly")) {
        if (f.days.isEmpty())
            return {};
        const QString said = describeCron(scheduleFor(f));
        return said;
    }
    if (f.kind == QLatin1String("monthly"))
        return QStringLiteral("Monthly on day %1 at ").arg(f.dayOfMonth) + time;
    if (f.kind == QLatin1String("hourly"))
        return f.minute == 0 ? QStringLiteral("At the top of every hour") : QStringLiteral("Every hour at :%1").arg(f.minute, 2, 10, QLatin1Char('0'));
    if (f.kind == QLatin1String("quarter"))
        return QStringLiteral("Every 15 minutes");
    return describeCron(f.custom);
}

namespace {
QString blueprintString(const QJsonValue &value) {
    if (value.isString())
        return value.toString();
    if (value.isDouble())
        return QString::number(value.toDouble(), 'g', 15);
    if (value.isBool())
        return value.toBool() ? QStringLiteral("true") : QStringLiteral("false");
    return {};
}
QString capitalised(const QString &text) {
    if (text.isEmpty())
        return text;
    return text.left(1).toUpper() + text.mid(1);
}
} // namespace

namespace {
std::optional<BlueprintField> blueprintFieldFromJson(const QJsonValue &json) {
    if (!json.isObject())
        return std::nullopt;
    const QJsonObject o = json.toObject();
    BlueprintField field;
    field.name = o.value("name").toString().trimmed();
    if (field.name.isEmpty())
        return std::nullopt;
    field.type = o.value("type").toString().trimmed().toLower();
    if (field.type.isEmpty())
        field.type = QStringLiteral("text");
    field.label = o.value("label").toString().trimmed();
    field.defaultValue = blueprintString(o.value("default"));
    for (const QJsonValue &v : o.value("options").toArray()) {
        const QString option = blueprintString(v);
        if (!option.isNull())
            field.options.append(option);
    }
    field.optional = o.value("optional").toBool(false);
    field.strict = o.value("strict").toBool(true);
    field.help = blueprintString(o.value("help"));
    return field;
}
} // namespace

QList<Blueprint> blueprintsFromJson(const QJsonValue &json) {
    QList<Blueprint> out;
    const QJsonArray array = json.isArray() ? json.toArray() : json.toObject().value("blueprints").toArray();
    QSet<QString> seenKeys;
    for (const QJsonValue &value : array) {
        if (!value.isObject())
            continue;
        const QJsonObject o = value.toObject();
        Blueprint blueprint;
        blueprint.key = o.value("key").toString().trimmed();
        if (blueprint.key.isEmpty() || seenKeys.contains(blueprint.key))
            continue;
        seenKeys.insert(blueprint.key);
        const QString named = o.value("title").toString().trimmed();
        blueprint.title = named.isEmpty() ? titleCase(blueprint.key) : named;
        blueprint.description = o.value("description").toString().trimmed();
        blueprint.category = o.value("category").toString();
        QSet<QString> seenFields;
        for (const QJsonValue &f : o.value("fields").toArray()) {
            const auto field = blueprintFieldFromJson(f);
            if (field && !seenFields.contains(field->name)) {
                seenFields.insert(field->name);
                blueprint.fields.append(*field);
            }
        }
        const QJsonObject prefill = o.value("prefill").toObject();
        for (auto it = prefill.begin(); it != prefill.end(); ++it) {
            if (it.value().isString() || it.value().isDouble())
                blueprint.prefill.insert(it.key(), blueprintString(it.value()));
        }
        out.append(blueprint);
    }
    return out;
}

BlueprintControl blueprintControl(const BlueprintField &field) {
    if (field.name == QLatin1String("deliver"))
        return BlueprintControl::Deliver;
    if (field.type == QLatin1String("time"))
        return BlueprintControl::Time;
    if (field.type == QLatin1String("enum") || field.type == QLatin1String("weekdays"))
        return field.options.isEmpty() ? BlueprintControl::Text : BlueprintControl::Choice;
    return BlueprintControl::Text;
}

QString blueprintFieldTitle(const BlueprintField &field) {
    return field.label.isEmpty() ? titleCase(field.name) : field.label;
}

bool isExampleDefault(const BlueprintField &field) {
    if (field.type != QLatin1String("text"))
        return false;
    static const QRegularExpression example(
        QStringLiteral(R"(^(?:an?|two or three|one or two|some)\s.*(?:\sor\s|,))"), QRegularExpression::CaseInsensitiveOption);
    return example.match(field.defaultValue.trimmed()).hasMatch();
}

std::optional<QPair<int, int>> blueprintTime(const QString &value) {
    static const QRegularExpression time(QStringLiteral(R"(^(\d{1,2}):(\d{2}))"));
    const QRegularExpressionMatch m = time.match(value.trimmed());
    if (!m.hasMatch())
        return std::nullopt;
    bool hourOk = false, minuteOk = false;
    const int hour = m.captured(1).toInt(&hourOk);
    const int minute = m.captured(2).toInt(&minuteOk);
    if (!hourOk || !minuteOk || hour < 0 || hour > 23 || minute < 0 || minute > 59)
        return std::nullopt;
    return QPair<int, int>{hour, minute};
}

QString blueprintTimeValue(int hour, int minute) {
    return QStringLiteral("%1:%2").arg(hour, 2, 10, QLatin1Char('0')).arg(minute, 2, 10, QLatin1Char('0'));
}

QMap<QString, QString> seededBlueprintValues(const Blueprint &blueprint) {
    QMap<QString, QString> out;
    for (const BlueprintField &field : blueprint.fields) {
        if (blueprint.prefill.contains(field.name)) {
            const QString prefilled = blueprint.prefill.value(field.name);
            out.insert(field.name, field.name == QLatin1String("deliver") && (prefilled.isEmpty() || prefilled == QLatin1String("origin"))
                                       ? QStringLiteral("local") : prefilled);
            continue;
        }
        const QString seeded = field.defaultValue;
        if (field.name == QLatin1String("deliver") && (seeded.isEmpty() || seeded == QLatin1String("origin")))
            out.insert(field.name, QStringLiteral("local"));
        else if (isExampleDefault(field))
            out.insert(field.name, QString());
        else
            out.insert(field.name, seeded);
    }
    for (const BlueprintField &field : blueprint.fields) {
        if (blueprintControl(field) != BlueprintControl::Time)
            continue;
        if (const auto parsed = blueprintTime(out.value(field.name)))
            out.insert(field.name, blueprintTimeValue(parsed->first, parsed->second));
        else
            out.insert(field.name, blueprintTimeValue(9, 0));
    }
    return out;
}

QString blueprintOptionLabel(const BlueprintField &field, const QString &option) {
    const QString value = option.trimmed();
    const QString lower = value.toLower();
    if (lower == QLatin1String("everyday"))
        return QObject::tr("Every day");
    if (lower == QLatin1String("weekdays"))
        return QObject::tr("Weekdays");
    if (lower == QLatin1String("weekends"))
        return QObject::tr("Weekends");
    if (lower == QLatin1String("sunday"))
        return QObject::tr("Sunday");
    if (lower == QLatin1String("monday"))
        return QObject::tr("Monday");
    if (lower == QLatin1String("tuesday"))
        return QObject::tr("Tuesday");
    if (lower == QLatin1String("wednesday"))
        return QObject::tr("Wednesday");
    if (lower == QLatin1String("thursday"))
        return QObject::tr("Thursday");
    if (lower == QLatin1String("friday"))
        return QObject::tr("Friday");
    if (lower == QLatin1String("saturday"))
        return QObject::tr("Saturday");
    bool number = false;
    const int n = value.toInt(&number);
    if (number) {
        if (field.name.endsWith(QLatin1String("_hour")) && n <= 23) {
            const int twelve = n % 12 == 0 ? 12 : n % 12;
            return QStringLiteral("%1 %2").arg(twelve).arg(n < 12 ? QStringLiteral("AM") : QStringLiteral("PM"));
        }
        static const QRegularExpression minutes(QStringLiteral(R"(^interval_(?:min|minutes)$)"));
        if (minutes.match(field.name).hasMatch())
            return n == 60 ? QObject::tr("Every hour") : QObject::tr("Every %1 minutes").arg(n);
        static const QRegularExpression hours(QStringLiteral(R"(^interval_(?:h|hours)$)"));
        if (hours.match(field.name).hasMatch())
            return n == 1 ? QObject::tr("Every hour") : (n == 24 ? QObject::tr("Once a day") : QObject::tr("Every %1 hours").arg(n));
        return value;
    }
    return capitalised(value);
}

QString blueprintFieldHelp(const BlueprintField &field) {
    if (field.name == QLatin1String("deliver"))
        return {};
    if (field.type == QLatin1String("time"))
        return QObject::tr("Times follow the clock on the computer running Hermes.");
    if (blueprintControl(field) == BlueprintControl::Text)
        return {};
    QString text = field.help;
    static const QRegularExpression hours(QStringLiteral(R"(\s*\(24h\))"), QRegularExpression::CaseInsensitiveOption);
    text.remove(hours);
    text = text.trimmed();
    return text.isEmpty() ? QString() : capitalised(text);
}

QString blueprintPlaceholder(const BlueprintField &field) {
    const QString help = field.help.trimmed();
    return help.isEmpty() ? blueprintFieldTitle(field) : capitalised(help);
}

QString cleanFieldError(const QString &message) {
    static const QRegularExpression code(QStringLiteral(R"(^\d+:\s*)"));
    QString out = message;
    out.remove(code);
    return out;
}

QString blueprintFieldNamed(const QString &error, const Blueprint &blueprint) {
    QStringList names;
    for (const BlueprintField &field : blueprint.fields)
        names << field.name;
    static const QRegularExpression missing(QStringLiteral(R"(missing required value:\s*([\w-]+))"));
    if (const auto match = missing.match(error); match.hasMatch() && names.contains(match.captured(1)))
        return match.captured(1);
    static const QRegularExpression assigned(QStringLiteral(R"(^([\w-]+)=)"));
    if (const auto match = assigned.match(error); match.hasMatch() && names.contains(match.captured(1)))
        return match.captured(1);
    static const QRegularExpression time(QStringLiteral(R"(invalid time|a time is required)"), QRegularExpression::CaseInsensitiveOption);
    if (time.match(error).hasMatch()) {
        for (const BlueprintField &field : blueprint.fields)
            if (field.type == QLatin1String("time"))
                return field.name;
    }
    static const QRegularExpression recurrence(QStringLiteral(R"(unknown recurrence)"), QRegularExpression::CaseInsensitiveOption);
    if (recurrence.match(error).hasMatch() && names.contains(QLatin1String("recurrence")))
        return QStringLiteral("recurrence");
    static const QRegularExpression day(QStringLiteral(R"(unknown day)"), QRegularExpression::CaseInsensitiveOption);
    if (day.match(error).hasMatch() && names.contains(QLatin1String("day")))
        return QStringLiteral("day");
    return {};
}

bool blueprintIncomplete(const Blueprint &blueprint, const QMap<QString, QString> &values) {
    for (const BlueprintField &field : blueprint.fields)
        if (!field.optional && values.value(field.name).trimmed().isEmpty())
            return true;
    return false;
}

bool blueprintMatches(const Blueprint &blueprint, const QString &words) {
    const QString query = words.trimmed();
    return query.isEmpty() || blueprint.title.contains(query, Qt::CaseInsensitive)
           || blueprint.description.contains(query, Qt::CaseInsensitive);
}

} // namespace Jobs
