// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "diagnostics.h"

#include <QClipboard>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QRegularExpression>
#include <QSaveFile>
#include <QUuid>

namespace Diagnostics {

namespace {

const QString MaskText = QString::fromLatin1(Mask);
constexpr qsizetype Limit = 64 * 1024;

// Started when the program is loaded, as close to its start as Lookout can see.
QElapsedTimer &startClock() {
    static QElapsedTimer clock = [] {
        QElapsedTimer t;
        t.start();
        return t;
    }();
    return clock;
}
[[maybe_unused]] const bool clockStarted = (startClock(), true);

QString replaceAll(const QString &text, const QRegularExpression &re,
                   const std::function<QString(const QRegularExpressionMatch &)> &with) {
    QString out;
    qsizetype at = 0;
    auto it = re.globalMatch(text);
    while (it.hasNext()) {
        const QRegularExpressionMatch m = it.next();
        out += QStringView(text).mid(at, m.capturedStart() - at);
        out += with(m);
        at = m.capturedEnd();
    }
    out += QStringView(text).mid(at);
    return out;
}

// From an opening [ or { to its match, skipping strings; the end of the text when there is none.
qsizetype bracketEnd(const QString &text, qsizetype open) {
    int depth = 0;
    bool inString = false;
    for (qsizetype i = open; i < text.size(); ++i) {
        const QChar c = text.at(i);
        if (inString) {
            if (c == u'\\')
                ++i;
            else if (c == u'"')
                inString = false;
            continue;
        }
        if (c == u'"')
            inString = true;
        else if (c == u'[' || c == u'{')
            ++depth;
        else if ((c == u']' || c == u'}') && --depth == 0)
            return i + 1;
    }
    return text.size();
}

// Rule 3: a content key's value, quoted or a whole array or object.
QString contentKeys(const QString &text) {
    static const QRegularExpression key(
        QStringLiteral(R"re("(?:text|content|body|prompt|transcript|delta|input|output|arguments)"\s*:\s*)re"));
    QString out;
    qsizetype at = 0;
    auto it = key.globalMatch(text);
    while (it.hasNext()) {
        const QRegularExpressionMatch m = it.next();
        if (m.capturedStart() < at)
            continue;
        const qsizetype valueAt = m.capturedEnd();
        if (valueAt >= text.size())
            break;
        const QChar first = text.at(valueAt);
        qsizetype end = -1;
        if (first == u'"') {
            end = text.size();
            for (qsizetype i = valueAt + 1; i < text.size(); ++i) {
                if (text.at(i) == u'\\') {
                    ++i;
                } else if (text.at(i) == u'"') {
                    end = i + 1;
                    break;
                }
            }
        } else if (first == u'[' || first == u'{') {
            end = bracketEnd(text, valueAt);
        }
        if (end < 0 || QStringView(text).mid(valueAt, end - valueAt) == MaskText)
            continue;
        out += QStringView(text).mid(at, valueAt - at);
        out += MaskText;
        at = end;
    }
    out += QStringView(text).mid(at);
    return out;
}

bool mixedLettersDigits(QStringView s) {
    bool letter = false, digit = false;
    for (const QChar c : s) {
        letter = letter || c.isLetter();
        digit = digit || c.isDigit();
    }
    return letter && digit;
}

QString redactOnce(const QString &input) {
    QString text = input;
    // 1. Private keys.
    static const QRegularExpression pem(
        QStringLiteral(R"re(-----BEGIN [A-Z0-9 ]*PRIVATE KEY-----(?:.*?-----END [A-Z0-9 ]*PRIVATE KEY-----|.*$))re"),
        QRegularExpression::DotMatchesEverythingOption);
    text.replace(pem, MaskText);

    // 2. Quoted runs of more than 80 characters: the quotes stay.
    static const QList<QRegularExpression> quoted = [] {
        QList<QRegularExpression> list;
        list << QRegularExpression(QStringLiteral(R"re((\\")(?:(?!\\").){81,}?(\\"))re"), QRegularExpression::DotMatchesEverythingOption);
        const QList<QPair<QString, QString>> pairs{{"\"", "\""}, {"'", "'"}, {"\u201c", "\u201d"}, {"\u2018", "\u2019"}, {"`", "`"}};
        for (const auto &[open, close] : pairs)
            list << QRegularExpression(QStringLiteral(R"re((?<!\\)(%1)[^%2\\]{81,}(%2))re")
                                           .arg(QRegularExpression::escape(open), QRegularExpression::escape(close)));
        return list;
    }();
    for (const QRegularExpression &re : quoted)
        text = replaceAll(text, re, [](const QRegularExpressionMatch &m) { return m.captured(1) + MaskText + m.captured(2); });

    // 3. Message content.
    text = contentKeys(text);

    // 4. Credential headers, to the end of the line.
    static const QRegularExpression header(
        QStringLiteral(R"re(\b(Proxy-Authorization|Authorization|Set-Cookie|Cookie)(\s*+:\s*+)(?!\[redacted\]$)[^\n]+)re"),
        QRegularExpression::CaseInsensitiveOption | QRegularExpression::MultilineOption);
    text = replaceAll(text, header, [](const QRegularExpressionMatch &m) { return m.captured(1) + m.captured(2) + MaskText; });

    // 5. A web address's user and password.
    static const QRegularExpression userInfo(QStringLiteral(R"re(\b([a-z][a-z0-9+.-]*://)[^/\s@:"'<>]+:[^/\s@"'<>]*@)re"),
                                             QRegularExpression::CaseInsensitiveOption);
    text = replaceAll(text, userInfo, [](const QRegularExpressionMatch &m) { return m.captured(1) + MaskText + u'@'; });

    // 6. A web address's or a path's query and fragment; the path stays.
    static const QRegularExpression query(
        QStringLiteral(R"re(((?:\b[a-z][a-z0-9+.-]*://|(?<![\w/]))[^\s?#"'<>()]*/?[^\s?#"'<>()]*)([?#])[^\s)"'<>]+)re"),
        QRegularExpression::CaseInsensitiveOption);
    text = replaceAll(text, query, [](const QRegularExpressionMatch &m) {
        const QString before = m.captured(1);
        // Only a web address, or a path that starts with /.
        if (!before.contains(QStringLiteral("://")) && !before.startsWith(u'/'))
            return m.captured(0);
        return before + m.captured(2) + MaskText;
    });

    // 7. Assignments to a secret's name.
    static const QRegularExpression assignment(
        QStringLiteral(R"re(\b([\w.-]*?(?:password|passwd|pwd|passphrase|secret|token|api[ _-]?key|x-api-key|private_key|credentials?|signature|sig|ticket|otp|sessionid|session|sid|authorization|cookie))(["']?\s*[:=]\s*)(\[redacted\]|"[^"\n]*"?|'[^'\n]*'?|[^\s,;&)}\]"']+))re"),
        QRegularExpression::CaseInsensitiveOption);
    text = replaceAll(text, assignment, [](const QRegularExpressionMatch &m) {
        QString value = m.captured(3);
        if (value == MaskText)
            return m.captured(0);
        const QChar quote = value.isEmpty() ? QChar() : value.at(0);
        if (quote == u'"' || quote == u'\'')
            return m.captured(1) + m.captured(2) + quote + MaskText + (value.size() > 1 && value.endsWith(quote) ? QString(quote) : QString());
        return m.captured(1) + m.captured(2) + MaskText;
    });

    // 8. Bearer tokens.
    static const QRegularExpression bearer(QStringLiteral(R"re(\bBearer\s+(?!\[redacted\])[^\s"',;]+)re"),
                                           QRegularExpression::CaseInsensitiveOption);
    text.replace(bearer, QStringLiteral("Bearer ") + MaskText);

    // 9. Basic and Token values that look like secrets.
    static const QRegularExpression basic(QStringLiteral(R"re(\b(Basic|Token)\s+([A-Za-z0-9+/=._~-]{12,}))re"));
    text = replaceAll(text, basic, [](const QRegularExpressionMatch &m) {
        const QString value = m.captured(2);
        bool digit = false, lower = false, upper = false;
        for (const QChar c : value) {
            digit = digit || c.isDigit();
            lower = lower || c.isLower();
            upper = upper || c.isUpper();
        }
        return digit || value.endsWith(u'=') || (lower && upper) ? m.captured(1) + u' ' + MaskText : m.captured(0);
    });

    // 10. Providers' keys and tokens.
    static const QRegularExpression provider(QStringLiteral(
        R"re(\b(?:sk-[A-Za-z0-9_-]{8,}|[rs]k_(?:live|test)_[A-Za-z0-9]{8,}|xai-[A-Za-z0-9_-]{8,}|gsk_[A-Za-z0-9]{8,}|pplx-[A-Za-z0-9]{8,}|r8_[A-Za-z0-9]{8,}|hf_[A-Za-z0-9]{8,}|gh[pousr]_[A-Za-z0-9]{8,}|github_pat_[A-Za-z0-9_]{8,}|glpat-[A-Za-z0-9_-]{8,}|xox[abprs]-[A-Za-z0-9-]{8,}|AIza[0-9A-Za-z_-]{20,}|(?:AKIA|ASIA)[0-9A-Z]{12,}|eyJ[A-Za-z0-9_-]+\.[A-Za-z0-9_-]+\.[A-Za-z0-9_-]+))re"));
    text.replace(provider, MaskText);

    // 11. Ids: UUIDs, and long runs that mix letters and digits or are long hex.
    static const QRegularExpression uuid(
        QStringLiteral(R"re(\b[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}\b)re"), QRegularExpression::CaseInsensitiveOption);
    text.replace(uuid, MaskText);
    static const QRegularExpression longRun(QStringLiteral(R"re(\b[A-Za-z0-9]{24,}\b)re"));
    static const QRegularExpression hex(QStringLiteral(R"re(^[0-9a-fA-F]{32,}$)re"));
    text = replaceAll(text, longRun, [](const QRegularExpressionMatch &m) {
        const QString run = m.captured(0);
        return mixedLettersDigits(run) || hex.match(run).hasMatch() ? MaskText : run;
    });
    return text;
}

// An opening quote never closed, with 80 or more characters after it: masked to the end.
QString openQuote(const QString &text, bool cut) {
    qsizetype open = -1;
    QChar closer;
    for (qsizetype i = 0; i < text.size(); ++i) {
        const QChar c = text.at(i);
        if (c == u'\\') {
            ++i;
            continue;
        }
        if (open >= 0) {
            if (c == closer)
                open = -1;
            continue;
        }
        if (c == u'"' || c == u'`') {
            open = i;
            closer = c;
        } else if (c == QChar(0x201c)) {
            open = i;
            closer = QChar(0x201d);
        } else if (c == u'\'' && cut) {
            open = i;
            closer = u'\'';
        }
    }
    if (open < 0 || text.size() - open - 1 < 80)
        return text;
    if (QStringView(text).mid(open + 1) == MaskText)
        return text;
    return text.left(open + 1) + MaskText;
}

} // namespace

QString redact(const QString &input) {
    const bool cut = input.size() > Limit;
    QString text = cut ? input.left(Limit) : input;
    for (int pass = 0; pass < 4; ++pass) {
        const QString next = redactOnce(text);
        if (next == text)
            break;
        text = next;
    }
    return openQuote(text, cut);
}

qint64 sinceStart() { return startClock().elapsed(); }

namespace {
QString shortened(const QString &message) {
    QString one = redact(message).simplified();
    if (one.size() > 300)
        one = one.left(299) + QChar(0x2026);
    return one;
}
} // namespace

QList<Folded> fold(const QList<Error> &errors, int show) {
    QList<Folded> out;
    for (const Error &error : errors) {
        const QString message = shortened(error.message);
        auto it = std::find_if(out.begin(), out.end(), [&](const Folded &f) { return f.message == message; });
        if (it == out.end()) {
            out.append({message, 1, error.at});
        } else {
            ++it->count;
            if (error.at > it->last)
                it->last = error.at;
        }
    }
    if (out.size() > show)
        out.resize(show);
    return out;
}

QString meta(const Folded &error) {
    QStringList parts;
    if (error.count > 1)
        parts << QStringLiteral("×%1").arg(error.count);
    if (error.last.isValid())
        parts << QObject::tr("last %1").arg(QLocale().toString(error.last.toLocalTime().time(), QLocale::ShortFormat));
    return parts.join(QStringLiteral(" · "));
}

QString report(const QList<Section> &sections, const QList<Folded> &errors, const QList<Error> &earlier,
               const QDateTime &now) {
    const auto iso = [](const QDateTime &at) { return at.toUTC().toString(Qt::ISODateWithMs); };
    QStringList lines{QStringLiteral("Lookout diagnostics"), iso(now)};
    for (const Section &section : sections) {
        lines << QString() << section.title;
        for (const Row &row : section.rows) {
            const QString raw = !row.raw.isEmpty() && row.raw != row.label ? QStringLiteral(" [%1]").arg(row.raw) : QString();
            lines << QStringLiteral("  %1%2: %3").arg(row.label, raw, row.value);
        }
        if (!section.listTitle.isEmpty()) {
            lines << QStringLiteral("  %1:").arg(section.listTitle);
            if (section.list.isEmpty())
                lines << QStringLiteral("    %1").arg(section.listEmpty);
            for (const Row &row : section.list)
                lines << QStringLiteral("    %1: %2").arg(row.raw.isEmpty() ? row.label : row.raw, row.value);
        }
    }
    int total = 0;
    for (const Folded &error : errors)
        total += error.count;
    lines << QString() << QStringLiteral("Recent errors (%1)").arg(total);
    if (errors.isEmpty())
        lines << QStringLiteral("  None since launch");
    for (const Folded &error : errors) {
        QStringList parts;
        if (error.count > 1)
            parts << QStringLiteral("×%1").arg(error.count);
        if (error.last.isValid())
            parts << QStringLiteral("last ") + iso(error.last);
        lines << QStringLiteral("  ") + error.message + (parts.isEmpty() ? QString() : QStringLiteral(" (%1)").arg(parts.join(QStringLiteral(" · "))));
    }
    if (!earlier.isEmpty()) {
        lines << QString() << QStringLiteral("Before the last launch (%1)").arg(earlier.size());
        for (const Error &error : earlier)
            lines << QStringLiteral("  %1: %2").arg(iso(error.at), shortened(error.message));
    }
    for (QString &line : lines)
        line = redact(line);
    return lines.join(QLatin1Char('\n')) + QLatin1Char('\n');
}

// ---- Log

Log::Log() : m_run(QUuid::createUuid().toString(QUuid::WithoutBraces)) {}

Log &Log::instance() {
    static Log log;
    return log;
}

void Log::reset() {
    m_path.clear();
    m_build.clear();
    m_run = QUuid::createUuid().toString(QUuid::WithoutBraces);
    m_recent.clear();
    m_earlier.clear();
    m_kept.clear();
    emit changed();
}

void Log::setStore(const QString &path, const QString &build) {
    m_path = path;
    m_build = build;
    m_earlier.clear();
    QList<Error> mine;
    for (const Error &error : std::as_const(m_kept))
        if (error.run == m_run)
            mine.append(error);
    m_kept.clear();
    QFile file(path);
    if (!path.isEmpty() && file.open(QIODevice::ReadOnly)) {
        const QJsonObject root = QJsonDocument::fromJson(file.readAll()).object();
        if (root.value("build").toString() == build) {
            for (const QJsonValue &value : root.value("entries").toArray()) {
                const QJsonObject entry = value.toObject();
                Error error{redact(entry.value("message").toString().left(1000)),
                            QDateTime::fromMSecsSinceEpoch(qint64(entry.value("at").toDouble())), entry.value("run").toString()};
                if (error.message.isEmpty() || error.run == m_run)
                    continue;
                m_kept.append(error);
                m_earlier.append(error);
            }
        }
    }
    m_kept.append(mine);
    while (m_kept.size() > 20)
        m_kept.removeFirst();
    save();
    emit changed();
}

void Log::error(const QString &message) {
    const QString kept = redact(message.left(1000)).trimmed();
    if (kept.isEmpty())
        return;
    const Error error{kept, QDateTime::currentDateTime(), m_run};
    m_recent.prepend(error);
    if (m_recent.size() > 100)
        m_recent.removeLast();
    m_kept.append(error);
    while (m_kept.size() > 20)
        m_kept.removeFirst();
    save();
    emit changed();
}

void Log::save() {
    if (m_path.isEmpty())
        return;
    QJsonArray entries;
    for (const Error &error : std::as_const(m_kept))
        entries.append(QJsonObject{{"message", error.message}, {"at", double(error.at.toMSecsSinceEpoch())}, {"run", error.run}});
    QDir().mkpath(QFileInfo(m_path).absolutePath());
    QSaveFile file(m_path);
    if (!file.open(QIODevice::WriteOnly))
        return; // only the copy is lost
    file.write(QJsonDocument(QJsonObject{{"build", m_build}, {"entries", entries}}).toJson(QJsonDocument::Compact));
    file.commit();
}

QString failed(const QString &message) {
    Log::instance().error(message);
    return message;
}

// ---- Connections

void Connections::trying() {
    if (m_state == State::Trying)
        return;
    m_state = State::Trying;
    m_try.start();
    ++m_attempts;
}

void Connections::connected() {
    if (m_state == State::Connected)
        return;
    const qint64 took = m_state == State::Trying ? m_try.elapsed() : -1;
    m_state = State::Connected;
    if (!m_everConnected) {
        // The launch's own connection is no reconnect.
        m_everConnected = true;
        m_firstAt = sinceStart();
        m_firstMs = took;
        return;
    }
    ++m_reconnects;
    note(took >= 0 ? QObject::tr("Connected in %1 ms").arg(took) : QObject::tr("Connected"));
}

void Connections::failed(const QString &why) {
    if (m_state != State::Trying)
        return;
    m_state = State::Failed;
    if (m_everConnected)
        note(QObject::tr("Failed: %1 after %2 s").arg(why, QString::number(m_try.elapsed() / 1000.0, 'f', 1)));
}

void Connections::stopped() { m_state = State::Idle; }

void Connections::note(const QString &text) {
    m_recent.prepend({text, QDateTime::currentDateTime()});
    if (m_recent.size() > 12)
        m_recent.removeLast();
}

} // namespace Diagnostics

// ---- The page

DiagnosticsPage::DiagnosticsPage(QObject *parent) : QObject(parent) {
    m_copiedTimer.setSingleShot(true);
    m_copiedTimer.setInterval(2000);
    connect(&m_copiedTimer, &QTimer::timeout, this, [this] {
        m_copied = false;
        emit copiedChanged();
    });
    connect(&Diagnostics::Log::instance(), &Diagnostics::Log::changed, this, &DiagnosticsPage::refresh);
}

void DiagnosticsPage::refresh() {
    m_sections = m_collect ? m_collect() : QList<Diagnostics::Section>();
    m_errors = Diagnostics::fold(Diagnostics::Log::instance().recent());
    m_earlier = Diagnostics::Log::instance().earlier();
    emit changed();
}

namespace {
QVariantList rowsOf(const QList<Diagnostics::Row> &rows) {
    QVariantList out;
    for (const Diagnostics::Row &row : rows)
        out.append(QVariantMap{{"label", row.label}, {"value", row.value}});
    return out;
}
} // namespace

QVariantList DiagnosticsPage::sections() const {
    QVariantList out;
    for (const Diagnostics::Section &section : m_sections)
        out.append(QVariantMap{{"title", section.title}, {"rows", rowsOf(section.rows)}, {"listTitle", section.listTitle},
                               {"list", rowsOf(section.list)}, {"listEmpty", section.listEmpty}});
    return out;
}

QVariantList DiagnosticsPage::errors() const {
    QVariantList out;
    for (const Diagnostics::Folded &error : m_errors)
        out.append(QVariantMap{{"message", error.message}, {"meta", Diagnostics::meta(error)}});
    return out;
}

QVariantList DiagnosticsPage::earlier() const {
    QVariantList out;
    for (const Diagnostics::Error &error : m_earlier)
        out.append(QVariantMap{{"message", Diagnostics::redact(error.message)},
                               {"meta", QLocale().toString(error.at, QLocale::ShortFormat)}});
    return out;
}

int DiagnosticsPage::errorCount() const {
    int total = 0;
    for (const Diagnostics::Folded &error : m_errors)
        total += error.count;
    return total;
}

QString DiagnosticsPage::report() const {
    return Diagnostics::report(m_collect ? m_collect() : m_sections, Diagnostics::fold(Diagnostics::Log::instance().recent()),
                               Diagnostics::Log::instance().earlier(), QDateTime::currentDateTime());
}

void DiagnosticsPage::copy() {
    if (auto *clipboard = QGuiApplication::clipboard())
        clipboard->setText(report());
    m_copiedTimer.start();
    if (!m_copied) {
        m_copied = true;
        emit copiedChanged();
    }
}

void DiagnosticsPage::markReady() {
    if (m_readyAt < 0)
        m_readyAt = Diagnostics::sinceStart();
}
