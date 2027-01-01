// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "diagnostics.h"
#include "capabilities.h"

#include <QClipboard>
#include <QDateTime>
#include <QDesktopServices>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSharedPointer>
#include <QTcpSocket>
#include <QUrl>
#include <QUrlQuery>
#include <algorithm>

#include "gatewayclient.h"
#include "secretstore.h"
#include "sessions.h"

namespace Capabilities {

QString compact(qint64 n) {
    const auto one = [](double v, const char *unit) {
        const QString text = v < 10 ? QString::number(v, 'f', 1) : QString::number(qRound(v));
        return (text.endsWith(QLatin1String(".0")) ? text.chopped(2) : text) + QLatin1String(unit);
    };
    if (n >= 1'000'000)
        return one(n / 1'000'000.0, "M");
    if (n >= 1'000)
        return one(n / 1'000.0, "K");
    return QString::number(n);
}

QString stripLabel(const QString &label) {
    static const QRegularExpression lead(QStringLiteral(R"(^[\x{1F000}-\x{1FFFF}\x{2600}-\x{27BF}\x{2B00}-\x{2BFF}\x{FE0F}\x{200D}\s]+)"));
    QString out = label;
    out.remove(lead);
    return out.isEmpty() ? label : out;
}

QList<Item> skills(const QJsonArray &rows) {
    struct Row {
        Item item;
        qint64 usage;
    };
    QList<Row> list;
    for (const QJsonValue &value : rows) {
        const QJsonObject r = value.toObject();
        Row row;
        row.item.key = r.value("name").toString();
        if (row.item.key.isEmpty())
            continue;
        row.item.title = row.item.key;
        row.item.description = r.value("description").toString();
        row.item.on = r.value("enabled").toBool(true);
        row.item.provenance = r.value("provenance").toString();
        row.usage = r.value("usage").toInteger();
        const QString category = r.value("category").toString();
        QStringList meta;
        if (!category.isEmpty())
            meta << category;
        if (row.usage > 0)
            meta << QObject::tr("used %1×").arg(compact(row.usage));
        row.item.meta = meta.join(QStringLiteral(" · "));
        list << row;
    }
    std::sort(list.begin(), list.end(), [](const Row &a, const Row &b) {
        if (a.usage != b.usage)
            return a.usage > b.usage;
        return a.item.title.compare(b.item.title, Qt::CaseInsensitive) < 0;
    });
    QList<Item> out;
    for (const Row &row : std::as_const(list))
        out << row.item;
    return out;
}

QList<Item> officialSkills(const QJsonArray &rows, const QSet<QString> &installed) {
    QList<Item> out;
    for (const QJsonValue &value : rows) {
        const QJsonObject r = value.toObject();
        Item item;
        item.title = r.value("name").toString();
        if (item.title.isEmpty() || r.value("installed").toBool(false) || installed.contains(item.title))
            continue;
        item.key = r.value("identifier").toString();
        if (item.key.isEmpty()) {
            const QString category = r.value("category").toString();
            item.key = QStringLiteral("official/") + (category.isEmpty() ? QStringLiteral("general") : category)
                       + QLatin1Char('/') + item.title;
        }
        item.description = r.value("description").toString();
        item.meta = r.value("category").toString();
        item.canToggle = false;
        out << item;
    }
    std::sort(out.begin(), out.end(), [](const Item &a, const Item &b) { return a.title.compare(b.title, Qt::CaseInsensitive) < 0; });
    return out;
}

ScanBlock scanBlock(const QStringList &lines) {
    const QString text = lines.join(QLatin1Char('\n'));
    static const QRegularExpression current(QStringLiteral(R"(Not installed:\s+the security scan found\s+(?:(\d+)\s+)?high-risk\s+pattern)"),
                                            QRegularExpression::CaseInsensitiveOption);
    const QRegularExpressionMatch m = current.match(text);
    if (m.hasMatch()) {
        ScanBlock out;
        out.blocked = true;
        out.findings = m.captured(1).isEmpty() ? 0 : m.captured(1).toInt();
        static const QRegularExpression unverified(QStringLiteral(R"(never\s+installs\s+unverified)"),
                                                   QRegularExpression::CaseInsensitiveOption);
        out.unverified = unverified.match(text).hasMatch();
        return out;
    }
    static const QRegularExpression legacy(QStringLiteral(R"(Installation blocked:.*?\(([a-z_-]+) source \+ ([a-z_]+) verdict, (\d+) findings?\))"),
                                           QRegularExpression::CaseInsensitiveOption);
    const QRegularExpressionMatch l = legacy.match(text);
    if (l.hasMatch()) {
        ScanBlock out;
        out.blocked = true;
        out.findings = l.captured(3).toInt();
        out.unverified = l.captured(1).compare(QLatin1String("official"), Qt::CaseInsensitive) != 0;
        return out;
    }
    return {};
}

QString scanBlockWords(const ScanBlock &block) {
    QString flagged;
    if (block.findings > 0)
        flagged = block.unverified
            ? QObject::tr("The security scan flagged %n items to review and the skill comes from an unverified source.", nullptr, block.findings)
            : QObject::tr("The security scan flagged %n items to review.", nullptr, block.findings);
    else
        flagged = block.unverified
            ? QObject::tr("The security scan flagged risky patterns to review and the skill comes from an unverified source.")
            : QObject::tr("The security scan flagged risky patterns to review.");
    return flagged + QLatin1Char(' ') + QObject::tr("Read the scan before deciding whether to trust the author.");
}

RepoCheck pluginRepoCheck(const QString &repository) {
    RepoCheck out;
    const QString repo = repository.trimmed();
    if (repo.isEmpty())
        return out;
    const auto badForm = [&out] {
        out.error = QObject::tr("That doesn’t look like a repository address.");
        return out;
    };
    for (const QChar ch : repo)
        if (ch.isSpace() || ch.unicode() < 0x20 || ch.unicode() == 0x7f)
            return badForm();
    if (repo.startsWith(QLatin1Char('-')))
        return badForm();
    static const QRegularExpression https(QStringLiteral(R"(^https://[^/?#\s]+(?:[/?#].*)?$)"), QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression http(QStringLiteral(R"(^http://[^/?#\s]+(?:[/?#].*)?$)"), QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression ssh(QStringLiteral(R"(^ssh://([^/?#\s]+)(?:[/?#].*)?$)"), QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression scpLike(QStringLiteral(R"(^git@[^:\s]+:[^\s]+/[^\s]+$)"), QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression otherScheme(QStringLiteral(R"(^[A-Za-z][A-Za-z0-9+.-]*:)"));
    static const QRegularExpression ownerRepo(QStringLiteral(R"(^[A-Za-z0-9_.-]+/[A-Za-z0-9_.-]+(?:\.git)?$)"));
    if (repo.startsWith(QLatin1String("https://"), Qt::CaseInsensitive)) {
        if (!https.match(repo).hasMatch())
            return badForm();
        out.valid = true;
        return out;
    }
    if (repo.startsWith(QLatin1String("http://"), Qt::CaseInsensitive)) {
        if (!http.match(repo).hasMatch())
            return badForm();
        out.valid = true;
        out.insecure = true;
        return out;
    }
    if (repo.startsWith(QLatin1String("file:"), Qt::CaseInsensitive)) {
        if (repo.size() <= 5)
            return badForm();
        out.valid = true;
        out.insecure = true;
        return out;
    }
    if (repo.startsWith(QLatin1String("ssh://"), Qt::CaseInsensitive)) {
        const QRegularExpressionMatch match = ssh.match(repo);
        if (!match.hasMatch())
            return badForm();
        QString host = match.captured(1);
        if (host.contains(QLatin1Char('@')))
            host = host.section(QLatin1Char('@'), -1);
        if (host.startsWith(QLatin1Char('['))) {
            const int close = int(host.indexOf(QLatin1Char(']')));
            host = close > 0 ? host.mid(1, close - 1) : host;
        } else if (host.count(QLatin1Char(':')) == 1) {
            host = host.section(QLatin1Char(':'), 0, 0);
        }
        host = host.toLower();
        bool local = host == u"localhost" || host.endsWith(QLatin1String(".localhost")) || host == u"::1"
                     || host == u"0.0.0.0" || host.startsWith(QLatin1String("127."))
                     || host.startsWith(QLatin1String("10.")) || host.startsWith(QLatin1String("192.168."))
                     || host.startsWith(QLatin1String("169.254."));
        if (!local && host.startsWith(QLatin1String("172."))) {
            bool ok = false;
            const int second = host.section(QLatin1Char('.'), 1, 1).toInt(&ok);
            local = ok && second >= 16 && second <= 31;
        }
        out.valid = true;
        out.insecure = local;
        return out;
    }
    if (scpLike.match(repo).hasMatch()) {
        out.valid = true;
        return out;
    }
    if (otherScheme.match(repo).hasMatch()) {
        if (repo.section(QLatin1Char(':'), 1).isEmpty())
            return badForm();
        out.valid = true;
        out.insecure = true;
        return out;
    }
    if (ownerRepo.match(repo).hasMatch()) {
        out.valid = true;
        return out;
    }
    return badForm();
}

QString pluginRefCheck(const QString &ref) {
    const QString value = ref.trimmed();
    if (value.isEmpty())
        return {};
    static const QRegularExpression sha(QStringLiteral("^[0-9a-fA-F]{40}$"));
    if (!sha.match(value).hasMatch())
        return QObject::tr("Must be a full 40-character commit SHA (branches and tags are not accepted).");
    return {};
}

QString connectorNameCheck(const QString &name, const QStringList &taken) {
    static const QRegularExpression allowed(QStringLiteral("^[A-Za-z0-9._-]{1,64}$"));
    if (name.isEmpty() || !allowed.match(name).hasMatch())
        return QObject::tr("Names use 1-64 letters, digits, dots, dashes, or underscores.");
    for (const QString &other : taken)
        if (other.compare(name, Qt::CaseInsensitive) == 0)
            return QObject::tr("That name is already used.");
    return {};
}

bool connectorUrlValid(const QString &url) {
    const QString text = url.trimmed();
    static const QRegularExpression whitespace(QStringLiteral("\\s"));
    if (text.isEmpty() || text.contains(whitespace))
        return false;
    const QUrl parsed(text, QUrl::StrictMode);
    return parsed.isValid() && (parsed.scheme() == u"http" || parsed.scheme() == u"https")
           && !parsed.host().isEmpty();
}

bool mcpSecretKey(const QString &key) {
    static const QRegularExpression secret(QStringLiteral(
        "(?i)(?:^|[-_.])(?:authorization|proxy[-_]?authorization|cookie|set[-_]?cookie|token|secret|password|passwd|"
        "api[-_]?key|apikey|access[-_]?key|private[-_]?key|credential|credentials|auth|key)(?:$|[-_.])"));
    return secret.match(key.trimmed()).hasMatch();
}

namespace {

const char McpMask[] = "••••••";

QString mask() { return QString::fromUtf8(McpMask); }

QString maskTokenPatterns(const QString &text) {
    QString out = text;
    // SECRET_VALUE: known provider key shapes, JWTs, plus ${VAR} references (the phone masker hides them too).
    out.replace(QRegularExpression(QStringLiteral(
        R"(\b(?:sk-[A-Za-z0-9_-]{8,}|pk_[A-Za-z0-9_]{8,}|gh[pousr]_[A-Za-z0-9]{8,}|github_pat_[A-Za-z0-9_]{16,}|xox[baprs]-[A-Za-z0-9-]{8,}|glpat-[A-Za-z0-9_-]{8,}|AKIA[0-9A-Z]{16})\b)")), mask());
    out.replace(QRegularExpression(QStringLiteral(R"(eyJ[A-Za-z0-9_-]+\.[A-Za-z0-9_-]+\.[A-Za-z0-9_-]+)")), mask());
    out.replace(QRegularExpression(QStringLiteral(R"(\$\{[A-Za-z_][A-Za-z0-9_]*\})")), mask());
    // Header-style credentials in a log line, keeping the header name.
    static const QRegularExpression header(QStringLiteral(
        R"((?i)\b(authorization|proxy-authorization|x-api-key|api-key|cookie|set-cookie)\s*[:=]\s*(?:(?:bearer|basic)\s+)?[^\s,;]+)"));
    QRegularExpressionMatch match = header.match(out);
    while (match.hasMatch()) {
        const QString name = match.captured(1);
        out.replace(match.capturedStart(), match.capturedLength(), name + QStringLiteral(": ") + mask());
        match = header.match(out, match.capturedStart() + name.size() + 2 + mask().size());
    }
    out.replace(QRegularExpression(QStringLiteral(R"((?i)\bBearer\s+[A-Za-z0-9._~+/=-]{8,})")),
                QStringLiteral("Bearer ") + mask());
    // Secret query-style parameters outside a URL.
    out.replace(QRegularExpression(QStringLiteral(
        R"((?i)\b(token|secret|password|passwd|api_?key|apikey|access_token|refresh_token|code)=([^&\s]+))")),
        QStringLiteral("\\1=") + mask());
    // TOKEN_RUN: a UUID, or 16+ alphanumerics mixing letters and digits.
    out.replace(QRegularExpression(QStringLiteral(
        R"(\b[0-9a-fA-F]{8}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{12}\b)")), mask());
    out.replace(QRegularExpression(QStringLiteral(
        R"(\b(?=[A-Za-z0-9_-]{16,}\b)(?=[A-Za-z0-9_-]*[A-Za-z])(?=[A-Za-z0-9_-]*\d)[A-Za-z0-9_-]{16,}\b)")), mask());
    return out;
}

bool looksLikeSecretRun(const QString &text) {
    if (text.isEmpty())
        return false;
    return maskTokenPatterns(text) != text;
}

QString maskUrlText(const QString &url) {
    static const QRegularExpression parts(QStringLiteral(R"(^([A-Za-z][A-Za-z0-9+.-]*://)([^/?#]*)([^?#]*)(\?[^#]*)?(#.*)?$)"));
    const QRegularExpressionMatch m = parts.match(url);
    if (!m.hasMatch())
        return maskTokenPatterns(url);
    const QString scheme = m.captured(1);
    QString authority = m.captured(2);
    const QString path = m.captured(3);
    const QString query = m.captured(4);
    const QString fragment = m.captured(5);
    const int at = authority.lastIndexOf(QLatin1Char('@'));
    if (at >= 0)
        authority = mask() + authority.mid(at);
    QString pathOut;
    if (!path.isEmpty()) {
        QStringList pieces = path.split(QLatin1Char('/'));
        for (QString &piece : pieces)
            if (!piece.isEmpty() && looksLikeSecretRun(piece))
                piece = mask();
        pathOut = pieces.join(QLatin1Char('/'));
    }
    QString queryOut;
    if (!query.isEmpty()) {
        static const QRegularExpression secretParam(QStringLiteral(
            R"((?i)^(?:token|secret|password|passwd|api[_-]?key|apikey|access[_-]?token|refresh[_-]?token|code|sig|signature|auth|key)$)"));
        QStringList pairs = query.mid(1).split(QLatin1Char('&'));
        for (QString &pair : pairs) {
            const QString key = pair.section(QLatin1Char('='), 0, 0);
            if (secretParam.match(key).hasMatch())
                pair = key + QLatin1Char('=') + mask();
            else if (pair.contains(QLatin1Char('=')))
                pair = key + QLatin1Char('=') + maskTokenPatterns(pair.section(QLatin1Char('='), 1));
        }
        queryOut = QLatin1Char('?') + pairs.join(QLatin1Char('&'));
    }
    const QString fragmentOut = fragment.isEmpty() ? QString() : QLatin1Char('#') + maskTokenPatterns(fragment.mid(1));
    return scheme + authority + pathOut + queryOut + fragmentOut;
}

QString maskHeaderArg(const QString &arg) {
    const int colon = arg.indexOf(QLatin1Char(':'));
    if (colon > 0)
        return arg.left(colon + 1) + QLatin1Char(' ') + mask();
    return mask();
}

QJsonArray maskArgs(const QJsonArray &args) {
    static const QRegularExpression flag(QStringLiteral(
        R"((?i)^--?(?:token|api[-_]?key|secret|password|passwd|auth[-_]?token|access[-_]?token|header)$)"));
    QJsonArray out;
    bool wantsValue = false;
    bool wantsHeader = false;
    for (const QJsonValue &value : args) {
        const QString arg = value.toString();
        if (wantsValue) {
            out << (wantsHeader ? maskHeaderArg(arg) : arg.trimmed().isEmpty() ? arg : mask());
            wantsValue = false;
            wantsHeader = false;
            continue;
        }
        if (arg == u"-H" || arg == u"--header") {
            out << arg;
            wantsValue = true;
            wantsHeader = true;
            continue;
        }
        if (flag.match(arg).hasMatch()) {
            out << arg;
            wantsValue = true;
            wantsHeader = false;
            continue;
        }
        if (arg.startsWith(QLatin1String("--"))) {
            const int eq = int(arg.indexOf(QLatin1Char('=')));
            if (eq > 0) {
                const QString name = arg.left(eq);
                if (flag.match(name).hasMatch()) {
                    out << (name == u"--header" ? name + QLatin1Char('=') + maskHeaderArg(arg.mid(eq + 1))
                                                : name + QLatin1Char('=') + mask());
                    continue;
                }
            }
        }
        out << maskMcpText(arg);
    }
    return out;
}

QJsonValue maskEntryValue(const QJsonValue &value, const QString &key) {
    static const QRegularExpression secret(QStringLiteral(
        R"((?i)(?:^|[-_.])(?:authorization|proxy[-_]?authorization|cookie|set[-_]?cookie|token|secret|password|passwd|api[-_]?key|apikey|access[-_]?key|private[-_]?key|credential|credentials|auth|key)(?:$|[-_.]))"));
    const QString lower = key.toLower();
    if (lower == u"headers" && value.isObject()) {
        static const QSet<QString> safe{"accept", "accept-charset", "accept-encoding", "accept-language", "cache-control",
                                        "connection", "content-length", "content-type", "host", "user-agent", "range",
                                        "upgrade-insecure-requests"};
        QJsonObject out;
        const QJsonObject src = value.toObject();
        for (auto it = src.begin(); it != src.end(); ++it) {
            if (safe.contains(it.key().toLower()))
                out.insert(it.key(), it.value());
            else if (it.value().isString())
                out.insert(it.key(), mask());
            else
                out.insert(it.key(), maskEntryValue(it.value(), it.key()));
        }
        return out;
    }
    if ((lower == u"env" || lower == u"environment") && value.isObject()) {
        QJsonObject out;
        const QJsonObject src = value.toObject();
        for (auto it = src.begin(); it != src.end(); ++it)
            out.insert(it.key(), it.value().isString() || it.value().isDouble() || it.value().isBool()
                                     ? QJsonValue(mask()) : maskEntryValue(it.value(), it.key()));
        return out;
    }
    if (lower == u"auth" && value.isString())
        return value;
    if (lower == u"args" && value.isArray())
        return maskArgs(value.toArray());
    if (value.isObject()) {
        QJsonObject out;
        const QJsonObject src = value.toObject();
        for (auto it = src.begin(); it != src.end(); ++it)
            out.insert(it.key(), maskEntryValue(it.value(), it.key()));
        return out;
    }
    if (value.isArray()) {
        QJsonArray out;
        for (const QJsonValue &item : value.toArray())
            out << maskEntryValue(item, key);
        return out;
    }
    if (value.isString()) {
        const QString text = value.toString();
        if (secret.match(key.trimmed()).hasMatch() || mcpSecretKey(key))
            return mask();
        if (lower == u"url")
            return maskUrlText(text);
        return maskMcpText(text);
    }
    return value;
}

} // namespace

QString maskMcpText(const QString &text) {
    QString out;
    int last = 0;
    static const QRegularExpression links(QStringLiteral("https?://[^\\s\"'<>]+"));
    QRegularExpressionMatch match = links.match(text);
    while (match.hasMatch()) {
        out += text.mid(last, int(match.capturedStart()) - last);
        out += maskUrlText(match.captured());
        last = int(match.capturedEnd());
        match = links.match(text, last);
    }
    out += text.mid(last);
    return maskTokenPatterns(out);
}

QJsonObject maskMcpEntry(const QJsonObject &entry) {
    return maskEntryValue(entry, QString()).toObject();
}

QStringList mcpLogSection(const QStringList &lines, const QString &server) {
    QStringList clean;
    clean.reserve(lines.size());
    for (const QString &line : lines) {
        QString copy = line;
        while (copy.endsWith(QLatin1Char('\n')) || copy.endsWith(QLatin1Char('\r')))
            copy.chop(1);
        clean << copy;
    }
    static const QRegularExpression marker(QStringLiteral(R"(^===== starting MCP server '(.+)' =====$)"));
    int start = -1;
    for (int i = 0; i < clean.size(); ++i) {
        const QRegularExpressionMatch match = marker.match(clean.at(i));
        if (match.hasMatch() && match.captured(1) == server)
            start = i;
    }
    if (start < 0)
        return {};
    QStringList out;
    for (int i = start + 1; i < clean.size(); ++i) {
        if (marker.match(clean.at(i)).hasMatch())
            break;
        out << clean.at(i);
    }
    return out;
}

QHash<QString, qint64> toolUsage(const QJsonArray &rows) {
    QHash<QString, qint64> out;
    for (const QJsonValue &value : rows) {
        const QJsonObject row = value.toObject();
        QString name = row.value("tool").toString();
        if (name.isEmpty())
            name = row.value("name").toString();
        if (name.isEmpty())
            continue;
        const qint64 count = row.value("count").toInteger();
        if (count > 0)
            out.insert(name, out.value(name) + count);
    }
    return out;
}

ToolFilter toolFilter(const QJsonObject &entry) {
    ToolFilter out;
    const QJsonObject tools = entry.value("tools").toObject();
    out.hasInclude = tools.contains("include");
    for (const QJsonValue &value : tools.value("include").toArray())
        if (value.isString() && !out.include.contains(value.toString()))
            out.include << value.toString();
    for (const QJsonValue &value : tools.value("exclude").toArray())
        if (value.isString() && !out.exclude.contains(value.toString()))
            out.exclude << value.toString();
    return out;
}

bool toolEnabled(const QString &name, const ToolFilter &filter) {
    if (filter.hasInclude)
        return filter.include.contains(name);
    return !filter.exclude.contains(name);
}

QJsonObject setDisabledTools(const QJsonObject &entry, const QSet<QString> &disabled, const QStringList &discovered) {
    const ToolFilter filter = toolFilter(entry);
    QSet<QString> discoveredSet;
    QStringList order;
    for (const QString &name : discovered)
        if (!name.isEmpty() && !discoveredSet.contains(name)) {
            discoveredSet.insert(name);
            order << name;
        }
    QJsonObject out = entry;
    QJsonObject tools = out.value("tools").toObject();
    QStringList stored;
    for (const QString &name : filter.hasInclude ? filter.include : filter.exclude)
        if (!discoveredSet.contains(name))
            stored << name; // stored but not discovered this time: kept
    if (filter.hasInclude) {
        QStringList kept;
        for (const QString &name : order)
            if (!disabled.contains(name))
                kept << name;
        kept += stored;
        tools.insert(QStringLiteral("include"), QJsonArray::fromStringList(kept));
    } else {
        QStringList kept;
        for (const QString &name : order)
            if (disabled.contains(name))
                kept << name;
        kept += stored;
        if (kept.isEmpty())
            tools.remove(QStringLiteral("exclude"));
        else
            tools.insert(QStringLiteral("exclude"), QJsonArray::fromStringList(kept));
    }
    if (tools.isEmpty())
        out.remove(QStringLiteral("tools"));
    else
        out.insert(QStringLiteral("tools"), tools);
    return out;
}

bool entryLooksRedacted(const QJsonObject &entry) {
    for (auto it = entry.begin(); it != entry.end(); ++it) {
        const QJsonValue value = it.value();
        if (value.isString()) {
            const QString text = value.toString();
            if (text.contains(QChar(0x2022)) || text.contains(QLatin1String("***")))
                return true;
        } else if (value.isObject()) {
            if (entryLooksRedacted(value.toObject()))
                return true;
        } else if (value.isArray()) {
            for (const QJsonValue &item : value.toArray()) {
                if (item.isString()) {
                    const QString text = item.toString();
                    if (text.contains(QChar(0x2022)) || text.contains(QLatin1String("***")))
                        return true;
                } else if (item.isObject() && entryLooksRedacted(item.toObject())) {
                    return true;
                }
            }
        }
    }
    return false;
}

QList<Item> toolsets(const QJsonArray &rows, const QHash<QString, qint64> &usage, const QString &sort) {
    static const QSet<QString> hidden{"discord", "discord_admin", "yuanbao", "context_engine", "moa"};
    QList<Item> out;
    for (const QJsonValue &value : rows) {
        const QJsonObject r = value.toObject();
        Item item;
        item.key = r.value("name").toString();
        if (item.key.isEmpty() || hidden.contains(item.key))
            continue;
        const QString label = r.value("label").toString();
        item.title = stripLabel(label.isEmpty() ? item.key : label);
        item.description = r.value("description").toString();
        item.on = r.value("enabled").toBool();
        const QJsonArray toolRows = r.value("tools").toArray();
        for (const QJsonValue &tool : toolRows) {
            const QString name = tool.isString() ? tool.toString() : tool.toObject().value("name").toString();
            if (!name.isEmpty()) {
                item.toolNames << name;
                item.calls += usage.value(name);
            }
        }
        const int tools = int(toolRows.size());
        item.meta = item.calls > 0 ? QObject::tr("%1 uses").arg(compact(item.calls))
                                   : QObject::tr("%n tools", nullptr, tools);
        if (r.contains("configured") && !r.value("configured").toBool())
            item.warn = QObject::tr("Needs keys");
        out << item;
    }
    std::sort(out.begin(), out.end(), [sort](const Item &a, const Item &b) {
        if (sort == QLatin1String("most") && a.calls != b.calls)
            return a.calls > b.calls;
        return a.title.compare(b.title, Qt::CaseInsensitive) < 0;
    });
    return out;
}

QString toolProviderStatus(const QString &status) {
    if (status == u"ready")
        return QObject::tr("Ready");
    if (status == u"needs_keys")
        return QObject::tr("Needs keys");
    if (status == u"needs_setup")
        return QObject::tr("Setup required");
    if (status == u"needs_auth")
        return QObject::tr("Needs sign-in");
    return {};
}

QString statusWords(const QString &status, int tools) {
    if (status == u"ok" || status == u"connected")
        return tools > 0 ? QObject::tr("Connected · %n tools", nullptr, tools) : QObject::tr("Connected");
    if (status == u"probing" || status == u"connecting")
        return QObject::tr("Connecting…");
    if (status == u"off" || status == u"disabled")
        return QObject::tr("Off");
    if (status == u"needs-auth" || status == u"needs_auth")
        return QObject::tr("Needs sign-in");
    if (status == u"error" || status == u"failed")
        return QObject::tr("Couldn’t connect");
    return QObject::tr("Starts when needed");
}

QList<Item> servers(const QJsonArray &list, const QJsonArray &status) {
    QHash<QString, QJsonObject> states;
    for (const QJsonValue &value : status)
        states.insert(value.toObject().value("name").toString(), value.toObject());
    QList<Item> out;
    for (const QJsonValue &value : list) {
        const QJsonObject r = value.toObject();
        Item item;
        item.key = r.value("name").toString();
        if (item.key.isEmpty())
            continue;
        item.title = item.key;
        item.on = r.value("enabled").toBool(true);
        const QJsonObject state = states.value(item.key);
        // What the gateway says of it when on; a connector that's off has none, and starts when needed once on.
        QString live = state.value("status").toString();
        if (live.isEmpty() && state.value("connected").toBool())
            live = QStringLiteral("ok");
        if (live == u"off" || live == u"disabled")
            live.clear();
        const QString word = !item.on ? QStringLiteral("off") : live;
        const int tools = state.value("tools").toInt(r.value("tools").toInt());
        const QString words = statusWords(word, tools);
        item.status = live;
        item.tools = tools;
        item.detail = state.value("detail").toString();
        if (item.detail.isEmpty())
            item.detail = state.value("error").toString();
        item.plugin = r.value("plugin").toString();
        if (item.plugin.isEmpty())
            item.plugin = state.value("plugin").toString();
        item.fromPlugin = r.value("source").toString() == u"plugin" || state.value("source").toString() == u"plugin";
        item.auth = r.value("auth").toString();
        if (item.auth.isEmpty())
            item.auth = state.value("auth").toString();
        item.isUrl = !r.value("url").toString().isEmpty()
                     || (r.value("command").toString().isEmpty() && r.value("transport").toString() == u"http");
        const QJsonValue headers = r.value("headers");
        if (headers.isArray())
            item.hasHeaders = !headers.toArray().isEmpty();
        else if (headers.isObject())
            item.hasHeaders = !headers.toObject().isEmpty();
        if (r.value("has_headers").toBool())
            item.hasHeaders = true;
        if (word == u"error" || word == u"failed" || word == u"needs-auth" || word == u"needs_auth")
            item.warn = words;
        else
            item.meta = words;
        const QString url = r.value("url").toString();
        item.description = !url.isEmpty() ? QUrl(url).host() : r.value("command").toString();
        if (item.fromPlugin)
            item.description = QObject::tr("Provided by the %1 plugin.").arg(item.plugin);
        out << item;
    }
    std::sort(out.begin(), out.end(), [](const Item &a, const Item &b) { return a.title.compare(b.title, Qt::CaseInsensitive) < 0; });
    return out;
}

QList<Item> plugins(const QJsonArray &rows) {
    const auto stateWords = [](const QString &state) {
        if (state == u"app_not_running") return QObject::tr("App not running");
        if (state == u"hermes_not_connected") return QObject::tr("Connection missing");
        if (state == u"endpoint_unavailable") return QObject::tr("Not reachable");
        if (state == u"no_interactive_session") return QObject::tr("No session");
        if (state == u"version_too_old") return QObject::tr("Version too old");
        if (state == u"missing_app") return QObject::tr("App missing");
        return QObject::tr("Status unknown");
    };
    QList<Item> out;
    for (const QJsonValue &value : rows) {
        const QJsonObject r = value.toObject();
        Item item;
        item.title = r.value("name").toString();
        if (item.title.isEmpty())
            continue;
        item.key = r.value("key").toString();
        item.description = r.value("description").toString();
        item.version = r.value("version").toString();
        item.meta = item.version;
        item.source = r.value("source").toString();
        item.on = r.value("status").toString() == u"enabled";
        item.canToggle = !item.key.isEmpty();
        item.updateAvailable = r.value("update_available").toBool();
        const QString catalogVersion = r.value("catalog_version").toString();
        const QString catalogSha = r.value("catalog_sha").toString();
        QString target = r.value("update_target").toString();
        if (catalogVersion.isEmpty() && !catalogSha.isEmpty()) {
            target = catalogSha.left(8);
        } else if (catalogVersion.isEmpty() && !target.isEmpty()
                   && QRegularExpression(QStringLiteral("^[0-9a-fA-F]{40}$")).match(target).hasMatch()) {
            target = target.left(8);
        }
        item.updateTo = catalogVersion.isEmpty() ? target : catalogVersion;
        item.canUninstall = item.source == u"git" || item.source == u"user";
        item.settingsSchema = r.value("settings_schema").toArray();
        if (!item.canToggle) {
            item.key = QStringLiteral("name:") + item.title;
            item.why = QObject::tr("Update Hermes on your computer to turn this plugin on or off here.");
        }
        QStringList warns;
        for (const QJsonValue &server : r.value("servers").toArray()) {
            const QJsonObject s = server.toObject();
            const QString state = s.value("state").toString();
            if (state == u"connected")
                continue;
            const QString sentence = s.value("sentence").toString();
            warns << (sentence.isEmpty() ? stateWords(state) : sentence);
        }
        if (r.value("update_available").toBool())
            warns << QObject::tr("Update available");
        item.warn = warns.join(QStringLiteral(" · "));
        out << item;
    }
    std::sort(out.begin(), out.end(), [](const Item &a, const Item &b) { return a.title.compare(b.title, Qt::CaseInsensitive) < 0; });
    return out;
}

QString pluginSourceWords(const QString &source) {
    if (source == u"bundled") return QObject::tr("Comes with Hermes");
    if (source == u"catalog") return QObject::tr("From the Hermes catalog");
    if (source == u"git") return QObject::tr("Installed from Git");
    if (source == u"user") return QObject::tr("Installed by hand");
    return source;
}

namespace {

QString prettyJson(const QJsonValue &value) {
    if (value.isUndefined() || value.isNull())
        return {};
    QJsonDocument doc;
    if (value.isArray())
        doc.setArray(value.toArray());
    else if (value.isObject())
        doc.setObject(value.toObject());
    else
        return {};
    return QString::fromUtf8(doc.toJson(QJsonDocument::Indented)).trimmed();
}

struct ParsedSetting {
    QString key;
    QString type;
    QString label;
    QString description;
    QString env;
    QString initial;
    QStringList choices;
    bool required = false;
    bool hasValue = false;
    bool disabled = false;
};

ParsedSetting parseSetting(const QJsonObject &r) {
    ParsedSetting out;
    out.key = r.value("key").toString();
    out.type = r.value("type").toString();
    static const QSet<QString> known{"string", "number", "boolean", "enum", "secret", "json"};
    if (!known.contains(out.type))
        out.type = QStringLiteral("unknown");
    out.label = r.value("label").toString().isEmpty() ? out.key : r.value("label").toString();
    out.description = r.value("description").toString();
    out.env = r.value("env").toString();
    out.required = r.value("required").toBool();
    out.hasValue = r.value("has_value").toBool();
    for (const QJsonValue &choice : r.value("choices").toArray())
        out.choices << choice.toString();
    if (out.type == u"boolean") {
        out.initial = r.value("value").toBool() ? QStringLiteral("true") : QStringLiteral("false");
    } else if (out.type == u"number") {
        if (r.value("value").isDouble())
            out.initial = QString::number(r.value("value").toDouble());
    } else if (out.type == u"enum") {
        if (r.value("value").isString() && !r.value("value").toString().isEmpty())
            out.initial = r.value("value").toString();
        else if (!out.choices.isEmpty())
            out.initial = out.choices.first();
    } else if (out.type == u"json") {
        out.initial = prettyJson(r.value("value"));
    } else if (out.type == u"string") {
        out.initial = r.value("value").toString();
    } else if (out.type == u"secret") {
        out.initial.clear();
    } else {
        const QJsonValue value = r.value("value");
        const bool present = !value.isUndefined() && !value.isNull()
                             && !(value.isString() && value.toString().isEmpty());
        out.initial = present ? QStringLiteral("••••••••") : QString();
    }
    out.disabled = out.type == u"unknown" || (out.type == u"secret" && out.env.isEmpty());
    return out;
}

} // namespace

QVariantList pluginSettings(const QJsonArray &schema) {
    QVariantList out;
    for (const QJsonValue &value : schema) {
        const ParsedSetting field = parseSetting(value.toObject());
        if (field.key.isEmpty())
            continue;
        QVariantMap row;
        row.insert(QStringLiteral("key"), field.key);
        row.insert(QStringLiteral("type"), field.type);
        row.insert(QStringLiteral("label"), field.label);
        row.insert(QStringLiteral("description"), field.description);
        row.insert(QStringLiteral("required"), field.required);
        row.insert(QStringLiteral("initial"), field.initial);
        row.insert(QStringLiteral("choices"), field.choices);
        row.insert(QStringLiteral("env"), field.env);
        row.insert(QStringLiteral("hasValue"), field.hasValue);
        row.insert(QStringLiteral("disabled"), field.disabled);
        out << row;
    }
    return out;
}

SettingsSave pluginSettingsSave(const QJsonArray &schema, const QVariantMap &draft) {
    SettingsSave out;
    const auto fail = [&out](const QString &error) {
        out.values = {};
        out.secrets.clear();
        out.changed = false;
        out.error = error;
        return out;
    };
    for (const QJsonValue &value : schema) {
        const ParsedSetting field = parseSetting(value.toObject());
        if (field.key.isEmpty())
            continue;
        const QString raw = draft.value(field.key).toString();
        if (field.type == u"secret") {
            if (!raw.isEmpty() && !field.env.isEmpty())
                out.secrets.append({field.env, raw});
            continue;
        }
        if (field.type == u"unknown" || raw == field.initial)
            continue;
        if (field.type == u"string") {
            out.values.insert(field.key, raw);
        } else if (field.type == u"number") {
            bool ok = false;
            const double number = raw.trimmed().toDouble(&ok);
            if (raw.trimmed().isEmpty() || !ok)
                return fail(QObject::tr("%1: expected a number").arg(field.label));
            out.values.insert(field.key, number);
        } else if (field.type == u"boolean") {
            out.values.insert(field.key, raw == u"true");
        } else if (field.type == u"enum") {
            if (!field.choices.contains(raw))
                return fail(QObject::tr("%1: not one of %2").arg(field.label, field.choices.join(QStringLiteral(", "))));
            out.values.insert(field.key, raw);
        } else if (field.type == u"json") {
            QJsonParseError parseError;
            const QByteArray bytes = raw.trimmed().isEmpty() ? QByteArray("null") : raw.toUtf8();
            const QJsonDocument doc = QJsonDocument::fromJson(bytes, &parseError);
            if (parseError.error != QJsonParseError::NoError || (!doc.isObject() && !doc.isArray()))
                return fail(QObject::tr("%1: not valid JSON").arg(field.label));
            out.values.insert(field.key, doc.isObject() ? QJsonValue(doc.object()) : QJsonValue(doc.array()));
        }
    }
    out.changed = !out.values.isEmpty() || !out.secrets.isEmpty();
    return out;
}

bool matches(const Item &item, const QString &query) {
    const QString text = item.title + QLatin1Char(' ') + item.description + QLatin1Char(' ') + item.meta
                         + QLatin1Char(' ') + item.toolNames.join(QLatin1Char(' '));
    for (const QString &word : query.simplified().split(QLatin1Char(' '), Qt::SkipEmptyParts))
        if (!text.contains(word, Qt::CaseInsensitive))
            return false;
    return true;
}

QString stripFrontMatter(const QString &text) {
    if (!text.startsWith(QLatin1String("---")))
        return text;
    const int first = int(text.indexOf(QLatin1Char('\n')));
    if (first < 0 || text.left(first).trimmed() != QLatin1String("---"))
        return text;
    static const QRegularExpression close(QStringLiteral("(?:^|\\n)---[ \\t]*(?:\\r?\\n|$)"));
    const QRegularExpressionMatch match = close.match(text, first);
    return match.hasMatch() ? text.mid(match.capturedEnd()) : text;
}

} // namespace Capabilities

// ---- CapabilityModel

QVariant CapabilityModel::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() >= m_rows.size())
        return {};
    const Capabilities::Item &row = m_rows.at(index.row());
    switch (role) {
    case KeyRole: return row.key;
    case TitleRole: return row.title;
    case DescriptionRole: return row.description;
    case MetaRole: return row.meta;
    case WarnRole: return row.warn;
    case OnRole: return row.on;
    case CanToggleRole: return row.canToggle;
    case WhyRole: return row.why;
    case BusyRole: return m_busy.contains(row.key);
    }
    return {};
}

QHash<int, QByteArray> CapabilityModel::roleNames() const {
    return {{KeyRole, "key"}, {TitleRole, "title"}, {DescriptionRole, "description"}, {MetaRole, "meta"},
            {WarnRole, "warn"}, {OnRole, "on"}, {CanToggleRole, "canToggle"}, {WhyRole, "why"}, {BusyRole, "busy"}};
}

void CapabilityModel::set(const QList<Capabilities::Item> &rows, const QSet<QString> &busy) {
    m_busy = busy;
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

// ---- CapabilitiesPage

CapabilitiesPage::CapabilitiesPage(GatewayClient *client, BotModel *bots, QObject *parent)
    : QObject(parent), m_client(client), m_bots(bots) {
    m_actionPoll.setInterval(1200);
    connect(&m_actionPoll, &QTimer::timeout, this, &CapabilitiesPage::pollUninstall);
    m_installPoll.setInterval(1200);
    connect(&m_installPoll, &QTimer::timeout, this, &CapabilitiesPage::pollInstall);
    m_pluginInstallTimeout.setSingleShot(true);
    m_pluginInstallTimeout.setInterval(120000);
    connect(&m_pluginInstallTimeout, &QTimer::timeout, this, &CapabilitiesPage::timeoutPluginInstall);
    m_pluginInstallCooldown.setSingleShot(true);
    m_pluginInstallCooldown.setInterval(30000);
    connect(&m_pluginInstallCooldown, &QTimer::timeout, this, [this] {
        if (!m_pluginInstallCooling)
            return;
        m_pluginInstallCooling = false;
        emit changed();
    });
    m_connectorTestTimeout.setSingleShot(true);
    m_connectorTestTimeout.setInterval(60000);
    connect(&m_connectorTestTimeout, &QTimer::timeout, this, &CapabilitiesPage::timeoutConnectorTest);
    m_mcpOAuthPoll.setInterval(1000);
    connect(&m_mcpOAuthPoll, &QTimer::timeout, this, &CapabilitiesPage::mcpOAuthPoll);
    m_mcpOAuthTimeout.setSingleShot(true);
    m_mcpOAuthTimeout.setInterval(360000);
    connect(&m_mcpOAuthTimeout, &QTimer::timeout, this, [this] {
        if (!m_connectorSigningIn)
            return;
        failConnectorSignIn(tr("The sign-in took too long. Try again."));
    });
    connect(&m_mcpOAuthServer, &QTcpServer::newConnection, this, &CapabilitiesPage::onMcpOAuthConnection);
    m_browserOpener = [](const QUrl &url) { return QDesktopServices::openUrl(url); };
    m_connectorLogsPoll.setInterval(m_connectorLogsNormalMs);
    connect(&m_connectorLogsPoll, &QTimer::timeout, this, &CapabilitiesPage::loadConnectorLogs);
    m_toolPostSetupPoll.setInterval(1200);
    connect(&m_toolPostSetupPoll, &QTimer::timeout, this, &CapabilitiesPage::pollToolPostSetup);
}

QString CapabilitiesPage::botName() const {
    const BotModel::Bot *bot = m_bots->find(m_bot);
    return bot && !bot->name.isEmpty() ? bot->name : m_bot;
}

QString CapabilitiesPage::emptyText() const {
    if (!m_search.trimmed().isEmpty())
        return tr("No Results for “%1”").arg(m_search.trimmed());
    if (m_tab == u"skills")
        return tr("%1 has no skills yet.").arg(botName());
    if (m_tab == u"tools")
        return tr("No tools on this gateway.");
    if (m_tab == u"connectors")
        return tr("No connectors yet.");
    return tr("No plugins for %1.").arg(botName());
}

QString CapabilitiesPage::footer() const {
    if (m_tab == u"plugins")
        return tr("Plugin changes take effect after your gateway restarts.");
    if (m_tab == u"connectors" && m_lists.value(slot()).isEmpty())
        return tr("Add an MCP server %1 can use.").arg(botName());
    return tr("Changes apply to new chats.");
}

void CapabilitiesPage::reset() {
    ++m_generation;
    m_toolPostSetupPoll.stop();
    ++m_toolPostSetupGeneration;
    m_toolPostSetupRunning = false;
    m_toolPostSetupKey.clear();
    m_toolPostSetupBot.clear();
    m_toolPostSetupLastLine.clear();
    m_toolPostSetupPollsFailed = 0;
    ++m_toolSetupGeneration;
    ++m_toolGeneration;
    ++m_toolModelsGeneration;
    ++m_terminalGeneration;
    m_toolOpen = false;
    m_toolKey.clear();
    m_toolShowAll = false;
    m_toolSetupState.clear();
    m_toolHasCategory = false;
    m_toolProviders.clear();
    m_toolActiveProvider.clear();
    m_toolExpandedProvider.clear();
    m_toolSelectingProvider.clear();
    m_toolActiveSearch.clear();
    m_toolActiveExtract.clear();
    m_toolNousNotice = false;
    m_toolNousNoticeText.clear();
    m_toolKeyEditorOpen = false;
    m_toolKeyEditKey.clear();
    m_toolKeyEditPrompt.clear();
    m_toolKeyEditUrl.clear();
    m_toolKeyEditDefault.clear();
    m_toolKeyEditValue.clear();
    m_toolKeyEditEnv.clear();
    m_toolKeyEditIsSet = false;
    m_toolKeyBusy = false;
    m_toolKeyError.clear();
    m_toolSetupNoticeTitle.clear();
    m_toolSetupNoticeText.clear();
    m_toolSetupNoticeFailed = false;
    m_toolModels.clear();
    m_toolModelsProvider.clear();
    m_toolModelsCurrent.clear();
    m_toolSelectingModel.clear();
    m_terminalBackends.clear();
    m_terminalState.clear();
    m_terminalSelecting.clear();
    m_terminalConfirmOpen = false;
    m_terminalConfirmName.clear();
    m_terminalConfirmLabel.clear();
    m_terminalConfirmMessage.clear();
    m_allToolsConfirmOpen = false;
    m_toolRaw.clear();
    m_toolUsage.clear();
    m_toolUsageAvailable.clear();
    m_toolUsageAt.clear();
    m_actionPoll.stop();
    ++m_actionGeneration;
    m_actionName.clear();
    m_installPoll.stop();
    ++m_installGeneration;
    ++m_noticeGeneration;
    m_installing = false;
    m_installingSkill.clear();
    m_installIdentifier.clear();
    m_installName.clear();
    m_installBot.clear();
    m_installAction.clear();
    m_installNoticeTitle.clear();
    m_installNoticeText.clear();
    m_official.clear();
    m_available.set({}, {});
    ++m_pluginGeneration;
    m_pluginOpen = false;
    m_pluginKey.clear();
    m_pluginName.clear();
    m_pluginDescription.clear();
    m_pluginVersion.clear();
    m_pluginSource.clear();
    m_pluginOn = false;
    m_pluginCanToggle = true;
    m_pluginWhy.clear();
    m_pluginUpdateAvailable = false;
    m_pluginUpdateTo.clear();
    m_pluginCanUninstall = false;
    m_pluginUpdating = false;
    m_pluginRemoving = false;
    m_pluginUpdateConfirm.clear();
    m_pluginUpdateConfirmTitle.clear();
    m_pluginSchema = {};
    m_pluginSettings.clear();
    m_pluginSavingSettings = false;
    m_pluginSecrets.clear();
    m_pluginValues = {};
    m_pluginSecretIndex = 0;
    m_pluginSaveBot.clear();
    m_pluginSaveKey.clear();
    m_pluginSaveName.clear();
    m_pluginInstallTimeout.stop();
    m_pluginInstallCooldown.stop();
    ++m_pluginInstallGeneration;
    m_pluginInstallOpen = false;
    m_pluginInstallRepo.clear();
    m_pluginInstallEnable = true;
    m_pluginInstallForce = false;
    m_pluginInstallRef.clear();
    m_pluginInstallRepoError.clear();
    m_pluginInstallWarning.clear();
    m_pluginInstallPinError.clear();
    m_pluginInstallAlready.clear();
    m_pluginInstallBusy = false;
    m_pluginInstallCooling = false;
    m_pluginNoticeTitle.clear();
    m_pluginNoticeText.clear();
    m_pluginNoticeSetupKey.clear();
    m_connectorTestTimeout.stop();
    cancelConnectorSignIn(false);
    m_connectorLogsPoll.stop();
    ++m_connectorConfigGeneration;
    ++m_connectorLogsGeneration;
    m_connectorAdvancedOpen = false;
    m_connectorConfigState.clear();
    m_connectorConfigText.clear();
    m_connectorLogsOpen = false;
    m_connectorLogsLines.clear();
    m_connectorLogsState.clear();
    m_connectorLogsStale = false;
    m_connectorLogsInFlight = false;
    m_connectorLogsFailures = 0;
    ++m_connectorGeneration;
    m_connectorOpen = false;
    m_connectorKey.clear();
    m_connectorName.clear();
    m_connectorDescription.clear();
    m_connectorLiveStatus.clear();
    m_connectorTools = 0;
    m_connectorDetail.clear();
    m_connectorOn = false;
    m_connectorFromPlugin = false;
    m_connectorPlugin.clear();
    m_connectorAuth.clear();
    m_connectorHasHeaders = false;
    m_connectorIsUrl = false;
    m_connectorChecking = false;
    m_connectorRemoving = false;
    resetConnectorAdd();
    resetConnectorTools();
    m_connectorRecoveryEntry = {};
    m_connectorToolsSearch.clear();
    m_pendingConnectorName.clear();
    m_connectorNoticeText.clear();
    ++m_skillGeneration;
    m_skillOpen = false;
    m_skillName.clear();
    m_skillState.clear();
    m_skillContent.clear();
    m_skillError.clear();
    m_skillOn = false;
    m_skillCanUninstall = false;
    m_skillUninstalling = false;
    m_skillUninstallError.clear();
    m_lists.clear();
    m_loading.clear();
    m_errors.clear();
    m_queue.clear();
    m_writing = false;
    m_busy.clear();
    show_();
}

void CapabilitiesPage::show(const QString &bot) {
    if (m_bot.isEmpty() || (!bot.isEmpty() && !m_shown))
        m_bot = bot.isEmpty() ? QStringLiteral("default") : bot;
    if (!m_shown) {
        m_shown = true;
        emit shownChanged();
    }
    load(m_bot, m_tab);
    show_();
}

void CapabilitiesPage::hide() {
    if (!m_shown)
        return;
    m_shown = false;
    emit shownChanged();
}

void CapabilitiesPage::pickBot(const QString &bot) {
    if (bot.isEmpty() || bot == m_bot)
        return;
    if (m_connectorOpen && connectorToolsDirty()) {
        m_connectorToolsDiscardOpen = true;
        m_connectorToolsDiscardPending = QStringLiteral("bot:") + bot;
        emit changed();
        return;
    }
    if (m_skillOpen)
        closeSkill();
    if (m_pluginOpen)
        closePlugin();
    if (m_pluginInstallOpen)
        closePluginInstall();
    if (m_toolOpen)
        closeTool();
    m_allToolsConfirmOpen = false;
    if (m_connectorOpen)
        closeConnector();
    if (m_connectorAddOpen)
        closeConnectorAdd();
    m_pendingConnectorName.clear();
    m_connectorNoticeText.clear();
    m_pluginNoticeTitle.clear();
    m_pluginNoticeText.clear();
    m_pluginNoticeSetupKey.clear();
    m_bot = bot;
    if (!m_lists.contains(slot()))
        load(m_bot, m_tab);
    else if (m_tab == u"skills" && !m_official.contains(m_bot))
        loadOfficial(m_bot);
    show_();
}

void CapabilitiesPage::pickTab(const QString &tab) {
    static const QStringList known{"skills", "tools", "connectors", "plugins", "connect", "marketplace"};
    if (!known.contains(tab) || tab == m_tab)
        return;
    if (m_connectorOpen && connectorToolsDirty()) {
        m_connectorToolsDiscardOpen = true;
        m_connectorToolsDiscardPending = QStringLiteral("tab:") + tab;
        emit changed();
        return;
    }
    if (m_skillOpen)
        closeSkill();
    if (m_pluginOpen)
        closePlugin();
    if (m_pluginInstallOpen)
        closePluginInstall();
    if (m_toolOpen)
        closeTool();
    m_allToolsConfirmOpen = false;
    if (m_connectorOpen)
        closeConnector();
    if (m_connectorAddOpen)
        closeConnectorAdd();
    m_pendingConnectorName.clear();
    m_tab = tab;
    if (tab == QLatin1String("connect") || tab == QLatin1String("marketplace")) {
        show_();
        return;
    }
    if (!m_lists.contains(slot()))
        load(m_bot, m_tab);
    else if (m_tab == u"skills" && !m_official.contains(m_bot))
        loadOfficial(m_bot);
    show_();
}

void CapabilitiesPage::setSearch(const QString &search) {
    if (search == m_search)
        return;
    m_search = search;
    show_();
}

void CapabilitiesPage::refresh() {
    if (!m_pluginNoticeTitle.isEmpty() || !m_pluginNoticeText.isEmpty()) {
        m_pluginNoticeTitle.clear();
        m_pluginNoticeText.clear();
        m_pluginNoticeSetupKey.clear();
    }
    m_connectorNoticeText.clear();
    if (m_tab == u"tools")
        m_toolUsageAt.remove(m_bot);
    load(m_bot, m_tab);
}

void CapabilitiesPage::show_() {
    QList<Capabilities::Item> rows;
    for (const Capabilities::Item &item : m_lists.value(slot()))
        if (Capabilities::matches(item, m_search))
            rows << item;
    // Writes waiting or under way show as they will be.
    for (const Write &w : std::as_const(m_queue))
        if (w.bot == m_bot && w.tab == m_tab)
            for (Capabilities::Item &item : rows)
                if (item.key == w.key)
                    item.on = w.on;
    QSet<QString> busy;
    const QString prefix = slot() + QLatin1Char('/');
    for (const QString &key : std::as_const(m_busy))
        if (key.startsWith(prefix))
            busy.insert(key.mid(prefix.size()));
    m_items.set(rows, busy);
    // Official skills not installed yet, narrowed by the search.
    QList<Capabilities::Item> available;
    if (m_tab == u"skills" && m_official.contains(m_bot)) {
        QSet<QString> installed;
        for (const Capabilities::Item &item : m_lists.value(m_bot + QStringLiteral("/skills")))
            installed.insert(item.key);
        for (const Capabilities::Item &item : Capabilities::officialSkills(m_official.value(m_bot), installed))
            if (Capabilities::matches(item, m_search))
                available << item;
    }
    m_available.set(available, {});
    emit changed();
}

void CapabilitiesPage::loadOfficial(const QString &bot) {
    if (m_client->status() != GatewayClient::Status::Connected || bot.isEmpty())
        return;
    const int generation = m_generation;
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("profile"), bot);
    m_client->get(QStringLiteral("/api/skills/hub/official"), query, [this, bot, generation](int status, const QByteArray &body) {
        if (generation != m_generation)
            return;
        if (status != 200)
            return; // an older gateway has no official catalog: the Installed list still works
        const QJsonObject json = QJsonDocument::fromJson(body).object();
        m_official.insert(bot, json.value("skills").toArray());
        show_();
    });
}

void CapabilitiesPage::load(const QString &bot, const QString &tab) {
    if (tab == QLatin1String("connect") || tab == QLatin1String("marketplace"))
        return;
    if (m_client->status() != GatewayClient::Status::Connected || bot.isEmpty())
        return;
    const QString key = bot + QLatin1Char('/') + tab;
    m_loading.insert(key);
    if (tab == u"skills")
        loadOfficial(bot);
    emit changed();
    const int generation = m_generation;
    const auto done = [this, key, generation](const QList<Capabilities::Item> &items, const QString &error) {
        if (generation != m_generation)
            return;
        m_loading.remove(key);
        if (error.isEmpty()) {
            m_lists.insert(key, items);
            m_errors.remove(key);
            if (key == slot() && m_tab == u"plugins")
                syncPluginPage();
            if (key == slot() && m_tab == u"connectors") {
                if (!m_pendingConnectorName.isEmpty()) {
                    const QString pending = m_pendingConnectorName;
                    m_pendingConnectorName.clear();
                    const bool found = std::any_of(items.begin(), items.end(),
                                                   [&](const Capabilities::Item &i) { return i.key == pending; });
                    if (found)
                        openConnector(pending);
                    else
                        syncConnectorPage();
                } else {
                    syncConnectorPage();
                }
            }
        } else {
            m_errors.insert(key, error);
            if (key == slot() && m_tab == u"connectors")
                m_pendingConnectorName.clear();
        }
        show_();
    };
    const auto restFailed = [](int status, const QByteArray &body) {
        const QString detail = QJsonDocument::fromJson(body).object().value("detail").toString();
        if (status == 0)
            return tr("Your gateway didn't answer.");
        if (status == 404)
            return tr("This gateway doesn’t have this yet. Update Hermes on the computer running Hermes.");
        return detail.isEmpty() ? tr("The gateway answered %1.").arg(status) : detail;
    };
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("profile"), bot);
    if (tab == u"skills") {
        m_client->get(QStringLiteral("/api/skills"), query, [done, restFailed](int status, const QByteArray &body) {
            if (status != 200) {
                done({}, restFailed(status, body));
                return;
            }
            const QJsonDocument doc = QJsonDocument::fromJson(body);
            const QJsonArray rows = doc.isArray() ? doc.array() : doc.object().value("skills").toArray();
            done(Capabilities::skills(rows), {});
        });
        return;
    }
    if (tab == u"tools") {
        const int toolGeneration = m_generation;
        const QString toolBot = bot;
        m_client->get(QStringLiteral("/api/tools/toolsets"), query,
                      [this, key, toolGeneration, toolBot, restFailed](int status, const QByteArray &body) {
            if (toolGeneration != m_generation)
                return;
            m_loading.remove(key);
            if (status != 200) {
                m_errors.insert(key, restFailed(status, body));
                show_();
                return;
            }
            m_errors.remove(key);
            const QJsonDocument doc = QJsonDocument::fromJson(body);
            const QJsonArray rows = doc.isArray() ? doc.array() : doc.object().value("toolsets").toArray();
            m_toolRaw.insert(toolBot, rows);
            rebuildToolsList(toolBot);
            show_();
        });
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        if (!m_toolUsageAt.contains(toolBot) || now - m_toolUsageAt.value(toolBot) > 10 * 60 * 1000)
            loadToolUsage(toolBot);
        return;
    }
    const auto rpcFailed = [](const QJsonObject &error) {
        return error.value("code").toInt() == -32601
                   ? tr("This gateway doesn’t have this yet. Update Hermes on the computer running Hermes.")
                   : error.value("message").toString();
    };
    if (tab == u"connectors") {
        m_client->call(QStringLiteral("mcp.servers.list"), QJsonObject{{"profile", bot}},
                       [this, bot, done, rpcFailed, generation](const QJsonValue &list, const QJsonObject &error) {
            if (!error.isEmpty()) {
                done({}, rpcFailed(error));
                return;
            }
            const QJsonArray servers = list.toObject().value("servers").toArray();
            checkToolRuleRecovery(bot, servers, [this, bot, done, rpcFailed, servers, generation](bool restored) {
                if (generation != m_generation)
                    return;
                if (restored) {
                    // The marker was put back: read the connectors again so the row shows.
                    load(bot, QStringLiteral("connectors"));
                    return;
                }
                m_client->call(QStringLiteral("mcp.servers.status"), QJsonObject{{"profile", bot}},
                               [servers, done](const QJsonValue &status, const QJsonObject &error) {
                    // Without a status the list still shows, each one as starting when needed.
                    done(Capabilities::servers(servers, error.isEmpty() ? status.toObject().value("servers").toArray() : QJsonArray{}), {});
                });
            });
        });
        return;
    }
    m_client->call(QStringLiteral("plugins.manage"), QJsonObject{{"action", "list"}, {"profile", bot}},
                   [done, rpcFailed](const QJsonValue &result, const QJsonObject &error) {
        if (!error.isEmpty()) {
            done({}, rpcFailed(error));
            return;
        }
        done(Capabilities::plugins(result.toObject().value("plugins").toArray()), {});
    });
}

void CapabilitiesPage::toggle(const QString &key, bool on) {
    const QList<Capabilities::Item> list = m_lists.value(slot());
    const auto it = std::find_if(list.begin(), list.end(), [&](const Capabilities::Item &i) { return i.key == key; });
    if (it == list.end() || !it->canToggle || m_client->status() != GatewayClient::Status::Connected)
        return;
    m_queue << Write{m_bot, m_tab, key, on};
    if (m_tab == u"skills" && m_skillOpen && key == m_skillName)
        m_skillOn = on;
    if (m_tab == u"plugins" && m_pluginOpen && key == m_pluginKey)
        m_pluginOn = on;
    if (m_tab == u"connectors" && m_connectorOpen && key == m_connectorKey)
        m_connectorOn = on;
    if (m_tab == u"tools" && m_toolOpen && key == m_toolKey)
        syncToolPage();
    show_();
    next();
}

// One write at a time: the gateway keeps one list of what's off per bot, so two at once could undo each other.
void CapabilitiesPage::next() {
    if (m_writing || m_queue.isEmpty())
        return;
    m_writing = true;
    const Write w = m_queue.first();
    m_busy.insert(w.bot + QLatin1Char('/') + w.tab + QLatin1Char('/') + w.key);
    show_();
    const int generation = m_generation;
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("profile"), w.bot);
    const auto rest = [this, w, generation](int status, const QByteArray &body) {
        if (generation != m_generation)
            return;
        const QString detail = QJsonDocument::fromJson(body).object().value("detail").toString();
        written(w, status == 200, status == 0 ? tr("Your gateway didn't answer.") : detail, false);
    };
    if (w.tab == u"skills") {
        m_client->send("PUT", QStringLiteral("/api/skills/toggle"), query, QJsonObject{{"name", w.key}, {"enabled", w.on}}, rest);
    } else if (w.tab == u"tools") {
        m_client->send("PUT", QStringLiteral("/api/tools/toolsets/%1").arg(QString::fromLatin1(QUrl::toPercentEncoding(w.key))), query,
                       QJsonObject{{"enabled", w.on}}, rest);
    } else if (w.tab == u"connectors") {
        m_client->send("PUT", QStringLiteral("/api/mcp/servers/%1/enabled").arg(QString::fromLatin1(QUrl::toPercentEncoding(w.key))),
                       query, QJsonObject{{"enabled", w.on}}, [this, w, generation, rest](int status, const QByteArray &body) {
            // The gateway reads its connectors again (no profile on this call); a failed reload is no error.
            if (status == 200 && generation == m_generation)
                m_client->call(QStringLiteral("reload.mcp"), QJsonObject{{"confirm", true}});
            rest(status, body);
        });
    } else {
        m_client->call(QStringLiteral("plugins.manage"),
                       QJsonObject{{"action", "toggle"}, {"profile", w.bot}, {"key", w.key}, {"enable", w.on}},
                       [this, w, generation](const QJsonValue &result, const QJsonObject &error) {
            if (generation != m_generation)
                return;
            written(w, error.isEmpty(), error.value("message").toString(), result.toObject().value("restart_required").toBool());
        });
    }
}

void CapabilitiesPage::written(const Write &w, bool ok, const QString &reason, bool restart) {
    m_writing = false;
    if (!m_queue.isEmpty())
        m_queue.removeFirst();
    m_busy.remove(w.bot + QLatin1Char('/') + w.tab + QLatin1Char('/') + w.key);
    const QString key = w.bot + QLatin1Char('/') + w.tab;
    QList<Capabilities::Item> &list = m_lists[key];
    QString title = w.key;
    for (Capabilities::Item &item : list)
        if (item.key == w.key) {
            title = item.title;
            if (ok) {
                item.on = w.on;
                // A connector's line says Off while it is off; its stored status is what it says when back on.
                if (w.tab == u"connectors") {
                    const QString word = item.on ? item.status : QStringLiteral("off");
                    const QString words = Capabilities::statusWords(word, item.tools);
                    item.meta.clear();
                    item.warn.clear();
                    if (word == u"error" || word == u"failed" || word == u"needs-auth" || word == u"needs_auth")
                        item.warn = words;
                    else
                        item.meta = words;
                }
            }
        }
    if (w.tab == u"skills" && m_skillOpen && w.bot == m_bot && w.key == m_skillName)
        for (const Capabilities::Item &item : list)
            if (item.key == w.key) {
                m_skillOn = item.on;
                break;
            }
    if (w.tab == u"plugins" && m_pluginOpen && w.bot == m_bot && w.key == m_pluginKey)
        for (const Capabilities::Item &item : list)
            if (item.key == w.key) {
                m_pluginOn = item.on;
                break;
            }
    if (w.tab == u"connectors" && m_connectorOpen && w.bot == m_bot && w.key == m_connectorKey) {
        syncConnectorPage();
        if (ok && !m_connectorFromPlugin) {
            if (w.on && (m_connectorToolsState.isEmpty() || m_connectorToolsState == u"off"))
                loadConnectorTools();
            else if (!w.on && m_connectorToolsState != u"off") {
                resetConnectorTools(QStringLiteral("off"));
                emit changed();
            }
        }
    }
    if (w.tab == u"tools" && m_toolOpen && w.bot == m_bot)
        syncToolPage();
    if (!ok && w.bulk) {
        // A bulk change stops at the first refusal.
        m_queue.erase(std::remove_if(m_queue.begin(), m_queue.end(), [&](const Write &item) {
            return item.bulk && item.bot == w.bot && item.tab == w.tab;
        }), m_queue.end());
        emit notice(Diagnostics::failed(tr("Couldn’t Update %1: %2").arg(title, reason.isEmpty() ? tr("the gateway refused it.") : reason)));
    } else if (!ok)
        emit notice(Diagnostics::failed(tr("Couldn’t Change %1: %2").arg(title, reason.isEmpty() ? tr("the gateway refused it.") : reason)));
    else if (restart)
        emit notice(w.on ? tr("%1 is on. Restart your gateway to apply it.").arg(title)
                         : tr("%1 is off. Restart your gateway to apply it.").arg(title));
    show_();
    next();
}

// ---- A skill's page

void CapabilitiesPage::openSkill(const QString &key) {
    if (!m_client || key.isEmpty())
        return;
    ++m_skillGeneration;
    m_skillOpen = true;
    m_skillName = key;
    m_skillState = QStringLiteral("loading");
    m_skillContent.clear();
    m_skillError.clear();
    m_skillUninstallError.clear();
    m_skillUninstalling = false;
    bool on = false;
    bool canUninstall = false;
    for (const Capabilities::Item &item : m_lists.value(m_bot + QStringLiteral("/skills")))
        if (item.key == key) {
            on = item.on;
            canUninstall = item.provenance == u"hub";
            break;
        }
    m_skillOn = on;
    m_skillCanUninstall = canUninstall;
    emit changed();
    const int generation = m_skillGeneration;
    const QString bot = m_bot;
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("profile"), bot);
    query.addQueryItem(QStringLiteral("name"), key);
    m_client->get(QStringLiteral("/api/skills/content"), query, [this, generation, bot, key](int status, const QByteArray &body) {
        if (generation != m_skillGeneration || !m_skillOpen || m_skillName != key || m_bot != bot)
            return;
        const QJsonObject json = QJsonDocument::fromJson(body).object();
        if (status != 200 || !json.value("content").isString()) {
            m_skillState = QStringLiteral("failed");
            const QString detail = json.value("detail").toString().trimmed();
            m_skillError = !detail.isEmpty() ? detail
                : status == 0 ? tr("Your gateway didn't answer.")
                : status == 404 ? tr("This skill isn’t on your gateway any more.")
                : tr("The gateway answered %1.").arg(status);
            emit changed();
            return;
        }
        m_skillContent = Capabilities::stripFrontMatter(json.value("content").toString());
        m_skillState = QStringLiteral("shown");
        emit changed();
    });
}

void CapabilitiesPage::closeSkill() {
    if (!m_skillOpen && m_skillState.isEmpty())
        return;
    ++m_skillGeneration;
    m_skillOpen = false;
    m_skillName.clear();
    m_skillState.clear();
    m_skillContent.clear();
    m_skillError.clear();
    m_skillOn = false;
    m_skillCanUninstall = false;
    m_skillUninstalling = false;
    m_skillUninstallError.clear();
    emit changed();
}

void CapabilitiesPage::retrySkill() {
    if (m_skillOpen && !m_skillName.isEmpty())
        openSkill(m_skillName);
}

void CapabilitiesPage::uninstallSkill() {
    if (!m_client || !m_skillOpen || !m_skillCanUninstall || m_skillUninstalling
            || m_client->status() != GatewayClient::Status::Connected)
        return;
    const QString bot = m_bot;
    const QString key = m_skillName;
    const QString title = key;
    m_skillUninstalling = true;
    m_skillUninstallError.clear();
    emit changed();
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("profile"), bot);
    m_client->post(QStringLiteral("/api/skills/hub/uninstall"), query, QJsonObject{{"name", key}},
                   [this, bot, key, title](int status, const QByteArray &body) {
        const QJsonObject json = QJsonDocument::fromJson(body).object();
        if (status != 200 || json.value("ok") == QJsonValue(false)) {
            QString why = json.value("detail").toString().trimmed();
            if (why.isEmpty())
                why = status == 0 ? tr("Your gateway didn't answer.") : tr("The gateway answered %1.").arg(status);
            m_skillUninstalling = false;
            if (m_skillOpen && m_bot == bot && m_skillName == key)
                m_skillUninstallError = why;
            emit notice(Diagnostics::failed(tr("Couldn’t Uninstall %1: %2").arg(title, why)));
            emit changed();
            return;
        }
        m_actionName = json.value("name").toString(QStringLiteral("skills-uninstall-") + key);
        m_actionBot = bot;
        m_actionKey = key;
        m_actionTitle = title;
        ++m_actionGeneration;
        pollUninstall();
        m_actionPoll.start();
    });
}

void CapabilitiesPage::pollUninstall() {
    if (!m_client || m_actionName.isEmpty())
        return;
    const int generation = m_actionGeneration;
    const QString name = m_actionName;
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("lines"), QStringLiteral("200"));
    query.addQueryItem(QStringLiteral("profile"), m_actionBot);
    m_client->get(QStringLiteral("/api/actions/%1/status").arg(QString::fromLatin1(QUrl::toPercentEncoding(name))), query,
                  [this, generation, name](int status, const QByteArray &body) {
        if (generation != m_actionGeneration || name != m_actionName)
            return;
        if (status == 404) {
            finishUninstall(false, tr("The gateway doesn’t have this yet. Update Hermes on the computer running Hermes."));
            return;
        }
        if (status != 200)
            return; // the link may be down: keep waiting for it to come back
        const QJsonObject json = QJsonDocument::fromJson(body).object();
        if (json.value("running").toBool(true))
            return;
        const bool ok = json.value("exit_code").isDouble() && json.value("exit_code").toInt() == 0;
        QString reason;
        if (!ok) {
            const QJsonArray lines = json.value("lines").toArray();
            for (int i = int(lines.size()) - 1; i >= 0; --i) {
                const QString line = lines.at(i).toString().trimmed();
                if (!line.isEmpty() && !line.startsWith(QLatin1String("==="))) {
                    reason = line;
                    break;
                }
            }
            if (reason.isEmpty())
                reason = json.value("exit_code").isDouble()
                    ? tr("Hermes stopped with an error (exit %1).").arg(json.value("exit_code").toInt())
                    : tr("The uninstall didn’t finish.");
        }
        finishUninstall(ok, reason);
    });
}

void CapabilitiesPage::finishUninstall(bool ok, const QString &reason) {
    m_actionPoll.stop();
    m_actionName.clear();
    ++m_actionGeneration;
    const QString bot = m_actionBot, key = m_actionKey, title = m_actionTitle;
    m_actionBot.clear();
    m_actionKey.clear();
    m_actionTitle.clear();
    const bool onPage = m_skillOpen && m_bot == bot && m_skillName == key;
    if (onPage) {
        m_skillUninstalling = false;
        if (!ok)
            m_skillUninstallError = reason;
    }
    if (ok) {
        QList<Capabilities::Item> &list = m_lists[bot + QStringLiteral("/skills")];
        list.erase(std::remove_if(list.begin(), list.end(), [&](const Capabilities::Item &item) { return item.key == key; }), list.end());
        if (onPage) {
            ++m_skillGeneration;
            m_skillOpen = false;
            m_skillName.clear();
            m_skillState.clear();
            m_skillContent.clear();
            m_skillError.clear();
            m_skillOn = false;
            m_skillCanUninstall = false;
            m_skillUninstallError.clear();
        }
        load(bot, QStringLiteral("skills"));
    } else {
        emit notice(Diagnostics::failed(tr("Couldn’t Uninstall %1: %2").arg(title, reason.isEmpty() ? tr("the gateway refused it.") : reason)));
    }
    show_();
}

// ---- Official skills

void CapabilitiesPage::installSkill(const QString &identifier, const QString &name) {
    if (!m_client || identifier.isEmpty() || m_installing
            || m_client->status() != GatewayClient::Status::Connected)
        return;
    const QString bot = m_bot;
    const QString title = name.isEmpty() ? identifier : name;
    m_installing = true;
    m_installingSkill = title;
    m_installIdentifier = identifier;
    m_installName = title;
    m_installBot = bot;
    m_installAction.clear();
    m_installNoticeTitle.clear();
    m_installNoticeText.clear();
    ++m_noticeGeneration;
    const int generation = m_generation;
    const int installGeneration = ++m_installGeneration;
    emit changed();
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("profile"), bot);
    m_client->post(QStringLiteral("/api/skills/hub/install"), query, QJsonObject{{"identifier", identifier}},
                   [this, generation, installGeneration](int status, const QByteArray &body) {
        if (generation != m_generation || installGeneration != m_installGeneration || !m_installing)
            return;
        const QJsonObject json = QJsonDocument::fromJson(body).object();
        if (status != 200 || json.value("ok") == QJsonValue(false)) {
            QString why = json.value("detail").toString().trimmed();
            if (why.isEmpty())
                why = status == 0 ? tr("Your gateway didn't answer.") : tr("The gateway answered %1.").arg(status);
            finishInstall(false, why);
            return;
        }
        m_installAction = json.value("name").toString();
        if (m_installAction.isEmpty())
            m_installAction = QStringLiteral("skills-install");
        m_installPoll.start();
        pollInstall();
    });
}

void CapabilitiesPage::pollInstall() {
    if (!m_client || m_installAction.isEmpty())
        return;
    const int generation = m_installGeneration;
    const int listGeneration = m_generation;
    const QString action = m_installAction;
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("lines"), QStringLiteral("200"));
    query.addQueryItem(QStringLiteral("profile"), m_installBot);
    m_client->get(QStringLiteral("/api/actions/%1/status").arg(QString::fromLatin1(QUrl::toPercentEncoding(action))), query,
                  [this, generation, listGeneration, action](int status, const QByteArray &body) {
        if (generation != m_installGeneration || listGeneration != m_generation
                || action != m_installAction || !m_installing)
            return;
        if (status == 404) {
            finishInstall(false, tr("The gateway doesn’t have this yet. Update Hermes on the computer running Hermes."));
            return;
        }
        if (status != 200)
            return; // the link may be down: keep waiting for it to come back
        const QJsonObject json = QJsonDocument::fromJson(body).object();
        if (json.value("running").toBool(true))
            return;
        const bool ok = json.value("exit_code").isDouble() && json.value("exit_code").toInt() == 0;
        if (ok) {
            finishInstall(true, {});
            return;
        }
        QStringList logs;
        for (const QJsonValue &value : json.value("lines").toArray()) {
            const QString line = value.toString().trimmed();
            if (!line.isEmpty() && !line.startsWith(QLatin1String("===")))
                logs << line;
        }
        const Capabilities::ScanBlock blocked = Capabilities::scanBlock(logs);
        if (blocked.blocked) {
            finishInstall(false, Capabilities::scanBlockWords(blocked));
            return;
        }
        QString reason = QStringList(logs.mid(qMax(0, int(logs.size()) - 3))).join(QLatin1Char('\n'));
        if (reason.isEmpty())
            reason = json.value("exit_code").isDouble()
                ? tr("Hermes stopped with an error (exit %1).").arg(json.value("exit_code").toInt())
                : tr("The install didn’t finish.");
        finishInstall(false, reason);
    });
}

void CapabilitiesPage::finishInstall(bool ok, const QString &reason) {
    m_installPoll.stop();
    ++m_installGeneration;
    m_installAction.clear();
    const QString name = m_installName.isEmpty() ? m_installIdentifier : m_installName;
    const QString bot = m_installBot;
    m_installing = false;
    m_installingSkill.clear();
    m_installIdentifier.clear();
    m_installName.clear();
    m_installBot.clear();
    if (!ok) {
        emit notice(Diagnostics::failed(tr("Couldn’t Install %1: %2").arg(name, reason.isEmpty() ? tr("the gateway refused it.") : reason)));
        emit changed();
        return;
    }
    const BotModel::Bot *b = m_bots->find(bot);
    const QString who = b && !b->name.isEmpty() ? b->name : bot;
    m_installNoticeTitle = tr("Installed %1").arg(name);
    m_installNoticeText = tr("%1 can use it in new chats.").arg(who);
    const int noticeGeneration = ++m_noticeGeneration;
    QTimer::singleShot(4000, this, [this, noticeGeneration] {
        if (noticeGeneration == m_noticeGeneration && !m_installNoticeTitle.isEmpty())
            dismissInstallNotice();
    });
    load(bot, QStringLiteral("skills"));
    emit changed();
}

void CapabilitiesPage::dismissInstallNotice() {
    if (m_installNoticeTitle.isEmpty() && m_installNoticeText.isEmpty())
        return;
    ++m_noticeGeneration;
    m_installNoticeTitle.clear();
    m_installNoticeText.clear();
    emit changed();
}

// ---- A plugin's page

void CapabilitiesPage::openPlugin(const QString &key) {
    if (key.isEmpty())
        return;
    const QList<Capabilities::Item> list = m_lists.value(slot());
    const auto it = std::find_if(list.begin(), list.end(), [&](const Capabilities::Item &i) { return i.key == key; });
    if (it == list.end())
        return;
    ++m_pluginGeneration;
    m_pluginOpen = true;
    m_pluginKey = it->key;
    m_pluginUpdating = false;
    m_pluginRemoving = false;
    m_pluginUpdateConfirm.clear();
    m_pluginUpdateConfirmTitle.clear();
    m_pluginSavingSettings = false;
    syncPluginPage();
    ++m_pluginSettingsVersion;
    emit changed();
}

void CapabilitiesPage::closePlugin() {
    if (!m_pluginOpen && m_pluginUpdateConfirm.isEmpty())
        return;
    ++m_pluginGeneration;
    m_pluginOpen = false;
    m_pluginKey.clear();
    m_pluginName.clear();
    m_pluginDescription.clear();
    m_pluginVersion.clear();
    m_pluginSource.clear();
    m_pluginOn = false;
    m_pluginCanToggle = true;
    m_pluginWhy.clear();
    m_pluginUpdateAvailable = false;
    m_pluginUpdateTo.clear();
    m_pluginCanUninstall = false;
    m_pluginUpdating = false;
    m_pluginRemoving = false;
    m_pluginUpdateConfirm.clear();
    m_pluginUpdateConfirmTitle.clear();
    m_pluginSchema = {};
    m_pluginSettings.clear();
    m_pluginSavingSettings = false;
    m_pluginSecrets.clear();
    m_pluginValues = {};
    m_pluginSecretIndex = 0;
    m_pluginSaveBot.clear();
    m_pluginSaveKey.clear();
    m_pluginSaveName.clear();
    emit changed();
}

void CapabilitiesPage::syncPluginPage() {
    if (!m_pluginOpen)
        return;
    for (const Capabilities::Item &item : m_lists.value(slot())) {
        if (item.key != m_pluginKey)
            continue;
        m_pluginName = item.title;
        m_pluginDescription = item.description;
        m_pluginVersion = item.version;
        m_pluginSource = Capabilities::pluginSourceWords(item.source);
        m_pluginOn = item.on;
        m_pluginCanToggle = item.canToggle;
        m_pluginWhy = item.why;
        m_pluginUpdateAvailable = item.updateAvailable;
        m_pluginUpdateTo = item.updateTo;
        m_pluginCanUninstall = item.canUninstall;
        m_pluginSchema = item.settingsSchema;
        const QVariantList fields = Capabilities::pluginSettings(m_pluginSchema);
        if (fields != m_pluginSettings) {
            m_pluginSettings = fields;
            ++m_pluginSettingsVersion;
        }
        break;
    }
}

void CapabilitiesPage::updatePlugin() {
    if (!m_client || !m_pluginOpen || !m_pluginUpdateAvailable || m_pluginUpdating || m_pluginRemoving
            || m_client->status() != GatewayClient::Status::Connected)
        return;
    m_pluginUpdateConfirm.clear();
    m_pluginUpdateConfirmTitle.clear();
    runPluginUpdate(false);
}

void CapabilitiesPage::runPluginUpdate(bool accept) {
    if (!m_client || !m_pluginOpen)
        return;
    m_pluginUpdating = true;
    const int generation = m_pluginGeneration;
    const QString bot = m_bot;
    const QString name = m_pluginName;
    emit changed();
    QJsonObject params{{"action", "update"}, {"profile", bot}, {"name", name}};
    if (accept)
        params.insert("accept_capabilities", true);
    m_client->call(QStringLiteral("plugins.manage"), params,
                   [this, generation, bot, name](const QJsonValue &result, const QJsonObject &error) {
        if (generation != m_pluginGeneration || !m_pluginOpen)
            return;
        m_pluginUpdating = false;
        const QJsonObject answer = result.toObject();
        if (!error.isEmpty()) {
            const QString why = error.value("message").toString().trimmed();
            emit notice(Diagnostics::failed(tr("Couldn’t Update %1: %2").arg(name, why.isEmpty() ? tr("the gateway refused it.") : why)));
            emit changed();
            return;
        }
        if (answer.value("ok").toBool(false)) {
            emit notice(tr("%1 updated. Restart your gateway to apply.").arg(name));
            load(bot, QStringLiteral("plugins"));
            emit changed();
            return;
        }
        if (answer.value("consent_required").toBool(false)) {
            QStringList delta;
            for (const QJsonValue &value : answer.value("delta_lines").toArray())
                delta << value.toString();
            const int max = 12;
            QString text = delta.mid(0, max).join(QLatin1Char('\n'));
            if (delta.size() > max)
                text += QLatin1Char('\n') + tr("and %1 more").arg(delta.size() - max);
            m_pluginUpdateConfirm = tr("The new version adds things the installed one does not have. Apply it only if you trust them:")
                + (text.isEmpty() ? QString() : QLatin1Char('\n') + text);
            m_pluginUpdateConfirmTitle = tr("%1 asks for more").arg(name);
            emit changed();
            return;
        }
        QString why = answer.value("detail").toString().trimmed();
        if (why.isEmpty())
            why = answer.value("error").toString().trimmed();
        if (why.isEmpty())
            why = tr("the gateway refused it.");
        emit notice(Diagnostics::failed(tr("Couldn’t Update %1: %2").arg(name, why)));
        emit changed();
    });
}

void CapabilitiesPage::confirmPluginUpdate() {
    if (m_pluginUpdateConfirm.isEmpty() || m_pluginUpdating || m_pluginRemoving)
        return;
    m_pluginUpdateConfirm.clear();
    m_pluginUpdateConfirmTitle.clear();
    runPluginUpdate(true);
}

void CapabilitiesPage::cancelPluginUpdate() {
    if (m_pluginUpdateConfirm.isEmpty())
        return;
    m_pluginUpdateConfirm.clear();
    m_pluginUpdateConfirmTitle.clear();
    emit changed();
}

void CapabilitiesPage::uninstallPlugin() {
    if (!m_client || !m_pluginOpen || !m_pluginCanUninstall || m_pluginUpdating || m_pluginRemoving
            || m_client->status() != GatewayClient::Status::Connected)
        return;
    m_pluginRemoving = true;
    const int generation = m_pluginGeneration;
    const QString bot = m_bot;
    const QString key = m_pluginKey;
    const QString name = m_pluginName;
    emit changed();
    m_client->call(QStringLiteral("plugins.manage"), QJsonObject{{"action", "remove"}, {"profile", bot}, {"name", name}},
                   [this, generation, bot, key, name](const QJsonValue &result, const QJsonObject &error) {
        if (generation != m_pluginGeneration || !m_pluginOpen)
            return;
        m_pluginRemoving = false;
        const QJsonObject answer = result.toObject();
        if (error.isEmpty() && answer.value("ok").toBool(true)) {
            emit notice(tr("%1 uninstalled. Restart your gateway to unload it.").arg(name));
            ++m_pluginGeneration;
            m_pluginOpen = false;
            m_pluginKey.clear();
            m_pluginName.clear();
            m_pluginDescription.clear();
            m_pluginVersion.clear();
            m_pluginSource.clear();
            m_pluginOn = false;
            m_pluginCanToggle = true;
            m_pluginWhy.clear();
            m_pluginUpdateAvailable = false;
            m_pluginUpdateTo.clear();
            m_pluginCanUninstall = false;
            m_pluginUpdateConfirm.clear();
            m_pluginUpdateConfirmTitle.clear();
            QList<Capabilities::Item> &list = m_lists[bot + QStringLiteral("/plugins")];
            list.erase(std::remove_if(list.begin(), list.end(), [&](const Capabilities::Item &item) {
                return item.key == key || item.title == name;
            }), list.end());
            load(bot, QStringLiteral("plugins"));
            emit changed();
            return;
        }
        QString why = error.value("message").toString().trimmed();
        if (why.isEmpty())
            why = answer.value("detail").toString().trimmed();
        if (why.isEmpty())
            why = answer.value("error").toString().trimmed();
        if (why.isEmpty())
            why = tr("the gateway refused it.");
        emit notice(Diagnostics::failed(tr("Couldn’t Uninstall %1: %2").arg(name, why)));
        emit changed();
    });
}

QString CapabilitiesPage::savePluginSettings(const QVariantMap &draft) {
    if (!m_client || !m_pluginOpen || !m_pluginCanToggle || m_pluginSavingSettings
            || m_pluginUpdating || m_pluginRemoving || m_client->status() != GatewayClient::Status::Connected)
        return QString();
    const Capabilities::SettingsSave save = Capabilities::pluginSettingsSave(m_pluginSchema, draft);
    if (!save.error.isEmpty())
        return save.error;
    if (!save.changed)
        return QString();
    m_pluginSavingSettings = true;
    m_pluginValues = save.values;
    m_pluginSecrets = save.secrets;
    m_pluginSecretIndex = 0;
    m_pluginSaveBot = m_bot;
    m_pluginSaveKey = m_pluginKey;
    m_pluginSaveName = m_pluginName;
    m_pluginSaveGeneration = m_pluginGeneration;
    emit changed();
    if (m_pluginSecrets.isEmpty())
        writePluginSettings();
    else
        writePluginSecret();
    return QString();
}

void CapabilitiesPage::writePluginSecret() {
    if (!m_client || !m_pluginOpen || !m_pluginSavingSettings
            || m_pluginSaveGeneration != m_pluginGeneration)
        return;
    if (m_pluginSecretIndex >= m_pluginSecrets.size()) {
        writePluginSettings();
        return;
    }
    const auto item = m_pluginSecrets.at(m_pluginSecretIndex);
    const int generation = m_pluginSaveGeneration;
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("profile"), m_pluginSaveBot);
    m_client->send("PUT", QStringLiteral("/api/env"), query, QJsonObject{{"key", item.first}, {"value", item.second}},
                   [this, generation](int status, const QByteArray &body) {
        if (generation != m_pluginGeneration || !m_pluginOpen || !m_pluginSavingSettings)
            return;
        const QJsonObject json = QJsonDocument::fromJson(body).object();
        if (status != 200 || json.value("ok") == QJsonValue(false)) {
            QString why = json.value("detail").toString().trimmed();
            if (why.isEmpty())
                why = status == 0 ? tr("Your gateway didn't answer.") : tr("The gateway answered %1.").arg(status);
            failPluginSave(why);
            return;
        }
        ++m_pluginSecretIndex;
        if (m_pluginSecretIndex < m_pluginSecrets.size())
            writePluginSecret();
        else
            writePluginSettings();
    });
}

void CapabilitiesPage::writePluginSettings() {
    if (!m_client || !m_pluginOpen || !m_pluginSavingSettings
            || m_pluginSaveGeneration != m_pluginGeneration)
        return;
    if (m_pluginValues.isEmpty()) {
        finishPluginSave();
        return;
    }
    const int generation = m_pluginSaveGeneration;
    const QString bot = m_pluginSaveBot;
    const QString key = m_pluginSaveKey;
    const QJsonObject values = m_pluginValues;
    m_client->call(QStringLiteral("plugins.manage"),
                   QJsonObject{{"action", "settings"}, {"profile", bot}, {"key", key}, {"values", values}},
                   [this, generation](const QJsonValue &result, const QJsonObject &error) {
        if (generation != m_pluginGeneration || !m_pluginOpen || !m_pluginSavingSettings)
            return;
        if (!error.isEmpty()) {
            failPluginSave(error.value("message").toString());
            return;
        }
        const QJsonObject answer = result.toObject();
        if (answer.value("ok") == QJsonValue(false)) {
            QString why = answer.value("detail").toString().trimmed();
            if (why.isEmpty())
                why = answer.value("error").toString().trimmed();
            if (why.isEmpty())
                why = tr("the gateway refused it.");
            failPluginSave(why);
            return;
        }
        finishPluginSave();
    });
}

void CapabilitiesPage::failPluginSave(const QString &why) {
    m_pluginSavingSettings = false;
    m_pluginSecrets.clear();
    m_pluginValues = {};
    m_pluginSecretIndex = 0;
    const QString name = m_pluginSaveName;
    m_pluginSaveName.clear();
    QString text = tr("Could not save %1 settings").arg(name);
    if (!why.isEmpty())
        text = tr("%1: %2").arg(text, why);
    emit notice(Diagnostics::failed(text));
    emit changed();
}

void CapabilitiesPage::finishPluginSave() {
    const QString bot = m_pluginSaveBot;
    const QString name = m_pluginSaveName;
    m_pluginSavingSettings = false;
    m_pluginSecrets.clear();
    m_pluginValues = {};
    m_pluginSecretIndex = 0;
    m_pluginSaveBot.clear();
    m_pluginSaveKey.clear();
    m_pluginSaveName.clear();
    ++m_pluginSettingsVersion;
    emit notice(tr("%1 settings saved.").arg(name));
    load(bot, QStringLiteral("plugins"));
    emit changed();
}

// ---- Install a plugin from Git

void CapabilitiesPage::setPluginInstallRepo(const QString &repo) {
    if (repo == m_pluginInstallRepo)
        return;
    m_pluginInstallRepo = repo;
    m_pluginInstallAlready.clear();
    refreshPluginInstallCheck();
    emit changed();
}

void CapabilitiesPage::setPluginInstallEnable(bool enable) {
    if (enable == m_pluginInstallEnable)
        return;
    m_pluginInstallEnable = enable;
    emit changed();
}

void CapabilitiesPage::setPluginInstallForce(bool force) {
    if (force == m_pluginInstallForce)
        return;
    m_pluginInstallForce = force;
    m_pluginInstallAlready.clear();
    emit changed();
}

void CapabilitiesPage::setPluginInstallRef(const QString &ref) {
    if (ref == m_pluginInstallRef)
        return;
    m_pluginInstallRef = ref;
    m_pluginInstallPinError = Capabilities::pluginRefCheck(ref);
    emit changed();
}

void CapabilitiesPage::refreshPluginInstallCheck() {
    const Capabilities::RepoCheck check = Capabilities::pluginRepoCheck(m_pluginInstallRepo);
    m_pluginInstallRepoError = check.error;
    m_pluginInstallWarning = check.insecure && check.error.isEmpty()
        ? tr("This URL uses an insecure or local scheme. Prefer https:// or git@ for production installs.") : QString();
    m_pluginInstallPinError = Capabilities::pluginRefCheck(m_pluginInstallRef);
}

bool CapabilitiesPage::pluginInstallCanGo() const {
    if (!m_pluginInstallOpen || m_pluginInstallBusy || m_pluginInstallCooling || !m_client
            || m_client->status() != GatewayClient::Status::Connected)
        return false;
    const Capabilities::RepoCheck check = Capabilities::pluginRepoCheck(m_pluginInstallRepo);
    return check.valid && check.error.isEmpty() && m_pluginInstallPinError.isEmpty();
}

void CapabilitiesPage::openPluginInstall() {
    if (m_pluginInstallBusy) {
        m_pluginInstallOpen = true;
        emit changed();
        return;
    }
    ++m_pluginInstallGeneration;
    m_pluginInstallOpen = true;
    m_pluginInstallRepo.clear();
    m_pluginInstallEnable = true;
    m_pluginInstallForce = false;
    m_pluginInstallRef.clear();
    m_pluginInstallRepoError.clear();
    m_pluginInstallWarning.clear();
    m_pluginInstallPinError.clear();
    m_pluginInstallAlready.clear();
    m_pluginInstallCooling = false;
    m_pluginInstallCooldown.stop();
    emit changed();
}

void CapabilitiesPage::closePluginInstall() {
    if (!m_pluginInstallOpen)
        return;
    m_pluginInstallOpen = false;
    emit changed();
}

void CapabilitiesPage::startPluginInstall() {
    if (!pluginInstallCanGo())
        return;
    const QString bot = m_bot;
    const QString repo = m_pluginInstallRepo.trimmed();
    const QString ref = m_pluginInstallRef.trimmed();
    const bool force = m_pluginInstallForce;
    const bool enable = m_pluginInstallEnable;
    m_pluginInstallBusy = true;
    m_pluginInstallAlready.clear();
    const int generation = ++m_pluginInstallGeneration;
    emit changed();
    QJsonObject params{{"action", "install"}, {"profile", bot}, {"identifier", repo},
                       {"force", force}, {"enable", enable}};
    if (!ref.isEmpty())
        params.insert("ref", ref);
    m_pluginInstallTimeout.start();
    m_client->call(QStringLiteral("plugins.manage"), params,
                   [this, generation, bot, repo](const QJsonValue &result, const QJsonObject &error) {
        if (generation != m_pluginInstallGeneration)
            return;
        m_pluginInstallTimeout.stop();
        m_pluginInstallBusy = false;
        if (!error.isEmpty()) {
            const QString message = error.value("message").toString().trimmed();
            const int code = error.value("code").toInt();
            if (code == 4090 || message.contains(QLatin1String("already installed"), Qt::CaseInsensitive)) {
                QString name = repo;
                const int at = message.indexOf(QLatin1String(" is already installed"), 0, Qt::CaseInsensitive);
                if (at > 0)
                    name = message.left(at);
                m_pluginInstallAlready = tr("%1 is already installed. Turn on Replace If Already Installed to install it again.").arg(name);
                emit changed();
                return;
            }
            finishPluginInstallFail(message);
            return;
        }
        const QJsonObject answer = result.toObject();
        if (answer.value("ok") == QJsonValue(false)) {
            QString why = answer.value("detail").toString().trimmed();
            if (why.isEmpty())
                why = answer.value("error").toString().trimmed();
            finishPluginInstallFail(why);
            return;
        }
        QString name = answer.value("plugin_name").toString();
        if (name.isEmpty())
            name = answer.value("name").toString();
        if (name.isEmpty()) {
            name = repo.section(QLatin1Char('/'), -1);
            if (name.endsWith(QLatin1String(".git")))
                name.chop(4);
        }
        QStringList vars;
        for (const QJsonValue &value : answer.value("missing_env").toArray())
            vars << value.toString();
        const bool restart = answer.value("restart_required").toBool()
                             && !answer.value("gateway_reloaded").toBool();
        QStringList lines;
        if (!vars.isEmpty())
            lines << tr("%1 is installed but needs a key before it can work: %2. Add it now, or the plugin’s tools will fail.")
                         .arg(name, vars.join(QStringLiteral(", ")));
        if (restart)
            lines << tr("Restart your gateway to finish.");
        const QJsonArray warnings = answer.value("warnings").toArray();
        const int maxWarn = 5;
        for (int i = 0; i < qMin(int(warnings.size()), maxWarn); ++i) {
            const QString warn = warnings.at(i).toString().trimmed();
            if (!warn.isEmpty())
                lines << warn;
        }
        if (warnings.size() > maxWarn)
            lines << tr("and %1 more").arg(int(warnings.size()) - maxWarn);
        m_pluginInstallOpen = false;
        m_pluginNoticeTitle = tr("Installed “%1”.").arg(name);
        m_pluginNoticeText = lines.join(QLatin1Char('\n'));
        m_pluginNoticeSetupKey = !vars.isEmpty()
            ? answer.value("activation").toObject().value("key").toString() : QString();
        load(bot, QStringLiteral("plugins"));
        emit changed();
    });
}

void CapabilitiesPage::finishPluginInstallFail(const QString &why) {
    QString text = tr("Couldn’t Install Plugin: %1").arg(why.isEmpty() ? tr("the gateway refused it.") : why);
    if (text.size() > 600)
        text = text.left(600);
    emit notice(Diagnostics::failed(text));
    emit changed();
}

void CapabilitiesPage::timeoutPluginInstall() {
    if (!m_pluginInstallBusy)
        return;
    ++m_pluginInstallGeneration;
    m_pluginInstallBusy = false;
    m_pluginInstallCooling = true;
    m_pluginInstallCooldown.start();
    emit notice(tr("Hermes stopped waiting for the install result, but the plugin may still be installing. Go back and refresh Plugins before trying Install again."));
    emit changed();
}

void CapabilitiesPage::dismissPluginNotice() {
    if (m_pluginNoticeTitle.isEmpty() && m_pluginNoticeText.isEmpty() && m_pluginNoticeSetupKey.isEmpty())
        return;
    m_pluginNoticeTitle.clear();
    m_pluginNoticeText.clear();
    m_pluginNoticeSetupKey.clear();
    emit changed();
}

// ---- A connector's page

QString CapabilitiesPage::connectorState() const {
    if (!m_connectorOpen)
        return {};
    if (!m_connectorOn)
        return QStringLiteral("off");
    const QString live = m_connectorLiveStatus;
    if (live == u"ok" || live == u"connected")
        return QStringLiteral("ok");
    if (live == u"probing" || live == u"connecting")
        return QStringLiteral("probing");
    if (live == u"needs-auth" || live == u"needs_auth")
        return QStringLiteral("needs-auth");
    if (live == u"error" || live == u"failed")
        return QStringLiteral("error");
    return QStringLiteral("unknown");
}

QString CapabilitiesPage::connectorStatusWords() const {
    const QString state = connectorState();
    if (state == u"ok")
        return Capabilities::statusWords(QStringLiteral("ok"), m_connectorTools);
    if (state == u"probing")
        return Capabilities::statusWords(QStringLiteral("probing"), 0);
    if (state == u"off")
        return Capabilities::statusWords(QStringLiteral("off"), 0);
    if (state == u"needs-auth")
        return Capabilities::statusWords(QStringLiteral("needs-auth"), 0);
    if (state == u"error")
        return Capabilities::statusWords(QStringLiteral("error"), 0);
    return Capabilities::statusWords(QString(), 0);
}

QString CapabilitiesPage::connectorStatusDetail() const {
    const QString state = connectorState();
    if (state == u"off")
        return tr("Turn it on to read the tools it brings.");
    if (state == u"needs-auth")
        return tr("Sign in to let this server answer.");
    if (state == u"error")
        return !m_connectorDetail.isEmpty() ? m_connectorDetail : tr("The server refused the connection.");
    return {};
}

void CapabilitiesPage::syncConnectorPage() {
    if (!m_connectorOpen)
        return;
    const QList<Capabilities::Item> list = m_lists.value(slot());
    const auto it = std::find_if(list.begin(), list.end(), [&](const Capabilities::Item &i) { return i.key == m_connectorKey; });
    if (it == list.end()) {
        ++m_connectorGeneration;
        m_connectorTestTimeout.stop();
        m_connectorOpen = false;
        m_connectorKey.clear();
        m_connectorName.clear();
        m_connectorDescription.clear();
        m_connectorLiveStatus.clear();
        m_connectorTools = 0;
        m_connectorDetail.clear();
        m_connectorOn = false;
        m_connectorFromPlugin = false;
        m_connectorPlugin.clear();
        m_connectorAuth.clear();
        m_connectorHasHeaders = false;
        m_connectorIsUrl = false;
        m_connectorChecking = false;
        m_connectorRemoving = false;
        resetConnectorTools();
        return;
    }
    m_connectorName = it->title;
    m_connectorDescription = it->description;
    m_connectorLiveStatus = it->status;
    m_connectorTools = it->tools;
    m_connectorDetail = it->detail;
    m_connectorOn = it->on;
    m_connectorFromPlugin = it->fromPlugin;
    m_connectorPlugin = it->plugin;
    m_connectorAuth = it->auth;
    m_connectorHasHeaders = it->hasHeaders;
    m_connectorIsUrl = it->isUrl;
}

void CapabilitiesPage::openConnector(const QString &key) {
    if (key.isEmpty())
        return;
    const QList<Capabilities::Item> list = m_lists.value(slot());
    const auto it = std::find_if(list.begin(), list.end(), [&](const Capabilities::Item &i) { return i.key == key; });
    if (it == list.end())
        return;
    if (m_connectorAdvancedOpen)
        closeConnectorAdvanced();
    if (m_connectorSigningIn)
        cancelConnectorSignIn(true);
    ++m_connectorGeneration;
    m_connectorOpen = true;
    m_connectorKey = key;
    m_connectorChecking = false;
    m_connectorRemoving = false;
    m_connectorTestTimeout.stop();
    m_connectorRecoveryEntry = {};
    syncConnectorPage();
    resetConnectorTools(m_connectorOn ? QString() : QStringLiteral("off"));
    emit changed();
    if (!m_connectorFromPlugin && m_connectorOn)
        loadConnectorTools();
}

void CapabilitiesPage::closeConnector() {
    if (!m_connectorOpen)
        return;
    if (connectorToolsDirty()) {
        m_connectorToolsDiscardOpen = true;
        m_connectorToolsDiscardPending = QStringLiteral("close");
        emit changed();
        return;
    }
    closeConnectorNow();
}

void CapabilitiesPage::closeConnectorNow() {
    if (!m_connectorOpen)
        return;
    if (m_connectorAdvancedOpen)
        closeConnectorAdvanced();
    cancelConnectorSignIn(true);
    ++m_connectorGeneration;
    m_connectorTestTimeout.stop();
    m_connectorOpen = false;
    m_connectorKey.clear();
    m_connectorName.clear();
    m_connectorDescription.clear();
    m_connectorLiveStatus.clear();
    m_connectorTools = 0;
    m_connectorDetail.clear();
    m_connectorOn = false;
    m_connectorFromPlugin = false;
    m_connectorPlugin.clear();
    m_connectorAuth.clear();
    m_connectorHasHeaders = false;
    m_connectorIsUrl = false;
    m_connectorChecking = false;
    m_connectorRemoving = false;
    m_connectorRecoveryEntry = {};
    resetConnectorTools();
    emit changed();
}

void CapabilitiesPage::testConnector() {
    if (!m_client || !m_connectorOpen || m_connectorChecking || m_connectorRemoving
            || m_client->status() != GatewayClient::Status::Connected)
        return;
    const QString bot = m_bot;
    const QString key = m_connectorKey;
    const QString name = m_connectorName;
    const int generation = m_connectorGeneration;
    m_connectorChecking = true;
    m_connectorTestTimeout.start();
    emit changed();
    m_client->call(QStringLiteral("mcp.servers.test"), QJsonObject{{"profile", bot}, {"name", key}},
                   [this, generation, bot, name](const QJsonValue &, const QJsonObject &error) {
        if (generation != m_connectorGeneration || !m_connectorOpen)
            return;
        m_connectorTestTimeout.stop();
        m_connectorChecking = false;
        if (!error.isEmpty()) {
            const QString why = error.value("message").toString().trimmed();
            emit notice(Diagnostics::failed(tr("Couldn’t Check %1: %2").arg(name, why.isEmpty() ? tr("the gateway refused it.") : why)));
        }
        load(bot, QStringLiteral("connectors"));
        if (m_connectorOpen && m_connectorOn && !m_connectorFromPlugin
                && (m_connectorToolsState == u"failed" || m_connectorToolsState == u"needs-auth"))
            loadConnectorTools();
        emit changed();
    });
}

void CapabilitiesPage::timeoutConnectorTest() {
    if (!m_connectorChecking)
        return;
    ++m_connectorGeneration;
    m_connectorChecking = false;
    m_connectorLiveStatus = QStringLiteral("error");
    m_connectorDetail = tr("The gateway was too busy to check this connector — try again.");
    emit notice(Diagnostics::failed(tr("Couldn’t Check %1: %2").arg(m_connectorName, m_connectorDetail)));
    emit changed();
}

void CapabilitiesPage::removeConnector() {
    if (!m_client || !m_connectorOpen || !connectorCanRemove()
            || m_client->status() != GatewayClient::Status::Connected)
        return;
    const QString bot = m_bot;
    const QString key = m_connectorKey;
    const QString name = m_connectorName;
    const int generation = m_connectorGeneration;
    m_connectorRemoving = true;
    emit changed();
    m_client->call(QStringLiteral("mcp.servers.remove"), QJsonObject{{"profile", bot}, {"name", key}},
                   [this, generation, bot, key, name](const QJsonValue &result, const QJsonObject &error) {
        if (generation != m_connectorGeneration || !m_connectorOpen)
            return;
        m_connectorRemoving = false;
        const bool notFound = error.value("code").toInt() == 4064;
        if (!error.isEmpty() && !notFound) {
            const QString why = error.value("message").toString().trimmed();
            emit notice(Diagnostics::failed(tr("Couldn’t Remove %1: %2").arg(name, why.isEmpty() ? tr("the gateway refused it.") : why)));
            emit changed();
            return;
        }
        if (error.isEmpty() && result.toObject().value("ok") == QJsonValue(false)) {
            QString why = result.toObject().value("detail").toString().trimmed();
            if (why.isEmpty())
                why = tr("the gateway refused it.");
            emit notice(Diagnostics::failed(tr("Couldn’t Remove %1: %2").arg(name, why)));
            emit changed();
            return;
        }
        // Removed: reload the gateway's connectors (a failed reload is no error), close the page and re-read the list.
        clearToolRuleRecovery(bot, key);
        m_client->call(QStringLiteral("reload.mcp"), QJsonObject{{"confirm", true}});
        QList<Capabilities::Item> &list = m_lists[bot + QStringLiteral("/connectors")];
        list.erase(std::remove_if(list.begin(), list.end(), [&](const Capabilities::Item &item) { return item.key == key; }), list.end());
        ++m_connectorGeneration;
        m_connectorTestTimeout.stop();
        m_connectorOpen = false;
        m_connectorKey.clear();
        m_connectorName.clear();
        m_connectorDescription.clear();
        m_connectorLiveStatus.clear();
        m_connectorTools = 0;
        m_connectorDetail.clear();
        m_connectorOn = false;
        m_connectorFromPlugin = false;
        m_connectorPlugin.clear();
        m_connectorAuth.clear();
        m_connectorHasHeaders = false;
        m_connectorIsUrl = false;
        m_connectorChecking = false;
        m_connectorRemoving = false;
        m_connectorRecoveryEntry = {};
        resetConnectorTools();
        load(bot, QStringLiteral("connectors"));
        emit changed();
    });
}

// ---- Add a connector

void CapabilitiesPage::resetConnectorAdd() {
    ++m_connectorAddGeneration;
    m_connectorAddOpen = false;
    m_connectorAddName.clear();
    m_connectorAddType = QStringLiteral("web");
    m_connectorAddUrl.clear();
    m_connectorAddAuth = QStringLiteral("none");
    m_connectorAddToken.clear();
    m_connectorAddHeaders.clear();
    m_connectorAddCommand.clear();
    m_connectorAddArgs.clear();
    m_connectorAddEnv.clear();
    m_connectorAddCwd.clear();
    m_connectorAddBusy = false;
    m_connectorAddTaken = false;
}

void CapabilitiesPage::setConnectorAddName(const QString &name) {
    if (name == m_connectorAddName)
        return;
    m_connectorAddName = name;
    m_connectorAddTaken = false;
    emit changed();
}

QString CapabilitiesPage::connectorAddNameError() const {
    if (!m_connectorAddOpen)
        return {};
    if (m_connectorAddTaken)
        return tr("That name is already used.");
    if (m_connectorAddName.isEmpty())
        return {};
    QStringList taken;
    for (const Capabilities::Item &row : m_lists.value(slot()))
        taken << row.key;
    return Capabilities::connectorNameCheck(m_connectorAddName, taken);
}

void CapabilitiesPage::setConnectorAddType(const QString &type) {
    if ((type != u"web" && type != u"command") || type == m_connectorAddType)
        return;
    m_connectorAddType = type;
    emit changed();
}

void CapabilitiesPage::setConnectorAddUrl(const QString &url) {
    if (url == m_connectorAddUrl)
        return;
    m_connectorAddUrl = url;
    emit changed();
}

void CapabilitiesPage::setConnectorAddAuth(const QString &auth) {
    if ((auth != u"none" && auth != u"oauth" && auth != u"bearer") || auth == m_connectorAddAuth)
        return;
    m_connectorAddAuth = auth;
    emit changed();
}

void CapabilitiesPage::setConnectorAddToken(const QString &token) {
    if (token == m_connectorAddToken)
        return;
    m_connectorAddToken = token;
    emit changed();
}

QVariantList CapabilitiesPage::connectorAddHeaders() const {
    QVariantList out;
    for (const auto &row : m_connectorAddHeaders)
        out << QVariantMap{{"key", row.first}, {"value", row.second}};
    return out;
}

void CapabilitiesPage::setConnectorAddHeaders(const QVariantList &rows) {
    QList<QPair<QString, QString>> next;
    for (const QVariant &value : rows) {
        const QVariantMap map = value.toMap();
        next << qMakePair(map.value("key").toString(), map.value("value").toString());
    }
    if (next == m_connectorAddHeaders)
        return;
    m_connectorAddHeaders = next;
    emit changed();
}

void CapabilitiesPage::setConnectorAddCommand(const QString &command) {
    if (command == m_connectorAddCommand)
        return;
    m_connectorAddCommand = command;
    emit changed();
}

void CapabilitiesPage::setConnectorAddArgs(const QStringList &args) {
    if (args == m_connectorAddArgs)
        return;
    m_connectorAddArgs = args;
    emit changed();
}

QVariantList CapabilitiesPage::connectorAddEnv() const {
    QVariantList out;
    for (const auto &row : m_connectorAddEnv)
        out << QVariantMap{{"key", row.first}, {"value", row.second}};
    return out;
}

void CapabilitiesPage::setConnectorAddEnv(const QVariantList &rows) {
    QList<QPair<QString, QString>> next;
    for (const QVariant &value : rows) {
        const QVariantMap map = value.toMap();
        next << qMakePair(map.value("key").toString(), map.value("value").toString());
    }
    if (next == m_connectorAddEnv)
        return;
    m_connectorAddEnv = next;
    emit changed();
}

void CapabilitiesPage::setConnectorAddCwd(const QString &cwd) {
    if (cwd == m_connectorAddCwd)
        return;
    m_connectorAddCwd = cwd;
    emit changed();
}

bool CapabilitiesPage::connectorAddDirty() const {
    if (!m_connectorAddName.isEmpty() || !m_connectorAddUrl.isEmpty() || !m_connectorAddToken.isEmpty()
            || !m_connectorAddCommand.isEmpty() || !m_connectorAddCwd.isEmpty()
            || m_connectorAddType != u"web" || m_connectorAddAuth != u"none"
            || !m_connectorAddArgs.isEmpty())
        return true;
    for (const auto &row : m_connectorAddHeaders)
        if (!row.first.isEmpty() || !row.second.isEmpty())
            return true;
    for (const auto &row : m_connectorAddEnv)
        if (!row.first.isEmpty() || !row.second.isEmpty())
            return true;
    return false;
}

bool CapabilitiesPage::connectorAddCanGo() const {
    if (!m_connectorAddOpen || m_connectorAddBusy || !m_client
            || m_client->status() != GatewayClient::Status::Connected)
        return false;
    if (m_connectorAddName.isEmpty() || !connectorAddNameError().isEmpty())
        return false;
    if (m_connectorAddType == u"web") {
        if (!Capabilities::connectorUrlValid(m_connectorAddUrl))
            return false;
    } else if (m_connectorAddType == u"command") {
        if (m_connectorAddCommand.trimmed().isEmpty())
            return false;
    } else {
        return false;
    }
    const auto pairsOk = [](const QList<QPair<QString, QString>> &rows) {
        for (const auto &row : rows)
            if (row.first.trimmed().isEmpty() && !row.second.isEmpty())
                return false;
        return true;
    };
    return pairsOk(m_connectorAddHeaders) && pairsOk(m_connectorAddEnv);
}

void CapabilitiesPage::openConnectorAdd() {
    if (m_connectorAddBusy)
        return;
    resetConnectorAdd();
    m_connectorAddOpen = true;
    emit changed();
}

void CapabilitiesPage::closeConnectorAdd() {
    if (!m_connectorAddOpen && !m_connectorAddBusy)
        return;
    resetConnectorAdd();
    emit changed();
}

void CapabilitiesPage::submitConnectorAdd() {
    if (!connectorAddCanGo())
        return;
    const QString bot = m_bot;
    const QString name = m_connectorAddName;
    QJsonObject config;
    if (m_connectorAddType == u"web") {
        config.insert(QStringLiteral("url"), m_connectorAddUrl.trimmed());
        if (m_connectorAddAuth == u"oauth")
            config.insert(QStringLiteral("auth"), QStringLiteral("oauth"));
        QJsonObject headers;
        for (const auto &row : std::as_const(m_connectorAddHeaders)) {
            const QString key = row.first.trimmed();
            if (!key.isEmpty())
                headers.insert(key, row.second);
        }
        if (!headers.isEmpty())
            config.insert(QStringLiteral("headers"), headers);
    } else {
        config.insert(QStringLiteral("command"), m_connectorAddCommand.trimmed());
        QStringList args;
        for (const QString &arg : std::as_const(m_connectorAddArgs))
            if (!arg.trimmed().isEmpty())
                args << arg;
        if (!args.isEmpty())
            config.insert(QStringLiteral("args"), QJsonArray::fromStringList(args));
        QJsonObject env;
        for (const auto &row : std::as_const(m_connectorAddEnv)) {
            const QString key = row.first.trimmed();
            if (!key.isEmpty())
                env.insert(key, row.second);
        }
        if (!env.isEmpty())
            config.insert(QStringLiteral("env"), env);
        if (!m_connectorAddCwd.trimmed().isEmpty())
            config.insert(QStringLiteral("cwd"), m_connectorAddCwd.trimmed());
    }
    QJsonObject params{{"profile", bot}, {"name", name}, {"config", config}};
    if (m_connectorAddType == u"web" && m_connectorAddAuth == u"bearer"
            && !m_connectorAddToken.trimmed().isEmpty())
        params.insert(QStringLiteral("bearer_token"), m_connectorAddToken.trimmed());
    m_connectorAddBusy = true;
    m_connectorAddTaken = false;
    const int generation = ++m_connectorAddGeneration;
    emit changed();
    m_client->call(QStringLiteral("mcp.servers.add"), params,
                   [this, generation, bot, name](const QJsonValue &result, const QJsonObject &error) {
        if (generation != m_connectorAddGeneration)
            return;
        m_connectorAddBusy = false;
        if (!error.isEmpty()) {
            finishConnectorAddFail(name, error.value("code").toInt(), error.value("message").toString().trimmed());
            return;
        }
        const QJsonObject answer = result.toObject();
        if (answer.value("ok") == QJsonValue(false)) {
            QString why = answer.value("detail").toString().trimmed();
            if (why.isEmpty())
                why = answer.value("error").toString().trimmed();
            finishConnectorAddFail(name, 0, why);
            return;
        }
        resetConnectorAdd();
        m_connectorNoticeText = tr("Saved. Its tools load in new chats.");
        m_pendingConnectorName = name;
        emit changed();
        m_client->call(QStringLiteral("reload.mcp"), QJsonObject{{"confirm", true}});
        load(bot, QStringLiteral("connectors"));
    });
}

void CapabilitiesPage::finishConnectorAddFail(const QString &name, int code, const QString &message) {
    if (code == 4090 && message.contains(QLatin1String("already exists"), Qt::CaseInsensitive)) {
        m_connectorAddTaken = true;
        emit changed();
        return;
    }
    QString why;
    if (code == 4090 && message.contains(QLatin1String("provided by plugin"), Qt::CaseInsensitive))
        why = tr("A plugin already provides a connector with this name.");
    else if (code == 4063)
        why = tr("Enter a web address or a command.");
    else if (code == 4001 && message.contains(QLatin1String("suspicious"), Qt::CaseInsensitive))
        why = tr("Your gateway refused this command because it looks unsafe. Check the command and its arguments.");
    else
        why = message.trimmed().isEmpty() ? tr("the gateway refused it.") : message.trimmed();
    emit notice(Diagnostics::failed(tr("Couldn’t Add %1: %2").arg(name, why)));
    emit changed();
}

void CapabilitiesPage::dismissConnectorNotice() {
    if (m_connectorNoticeText.isEmpty())
        return;
    m_connectorNoticeText.clear();
    emit changed();
}

// ---- Sign in to a connector with OAuth (HQ's spec 3x-capabilities §5.4)

bool CapabilitiesPage::connectorCanSignIn() const {
    if (!m_connectorOpen || !m_connectorIsUrl || m_connectorHasHeaders)
        return false;
    const QString state = connectorState();
    if (m_connectorAuth == u"oauth")
        return state == u"needs-auth" || state == u"error";
    if (m_connectorAuth.isEmpty() || m_connectorAuth == u"none")
        return state == u"needs-auth";
    return false;
}

void CapabilitiesPage::signInConnector() {
    if (!m_client || !m_connectorOpen || m_connectorSigningIn || !connectorCanSignIn()
            || m_client->status() != GatewayClient::Status::Connected)
        return;
    if (!m_mcpOAuthServer.listen(QHostAddress::LocalHost, 0)) {
        emit notice(Diagnostics::failed(tr("Couldn’t Sign In to %1: %2").arg(m_connectorName, m_mcpOAuthServer.errorString())));
        return;
    }
    const int generation = ++m_mcpOAuthGeneration;
    m_mcpOAuthBot = m_bot;
    m_mcpOAuthKey = m_connectorKey;
    m_mcpOAuthName = m_connectorName;
    m_mcpOAuthRedirect = QStringLiteral("http://127.0.0.1:%1/callback").arg(m_mcpOAuthServer.serverPort());
    m_mcpOAuthSession.clear();
    m_mcpOAuthAuthUrl.clear();
    m_mcpOAuthCallbackSent = false;
    m_mcpOAuthPollsFailed = 0;
    m_mcpOAuthConnections = 0;
    m_connectorSigningIn = true;
    emit changed();
    m_client->call(QStringLiteral("mcp.servers.oauth.start"),
                   QJsonObject{{"profile", m_mcpOAuthBot}, {"name", m_mcpOAuthKey},
                               {"client_redirect_uri", m_mcpOAuthRedirect}},
                   [this, generation](const QJsonValue &result, const QJsonObject &error) {
        if (generation != m_mcpOAuthGeneration || !m_connectorSigningIn)
            return;
        if (!error.isEmpty()) {
            const QString why = error.value("message").toString().trimmed();
            failConnectorSignIn(why.isEmpty() ? tr("the gateway refused it.") : why);
            return;
        }
        const QJsonObject answer = result.toObject();
        if (answer.value("ok") == QJsonValue(false)) {
            QString why = answer.value("detail").toString().trimmed();
            if (why.isEmpty())
                why = answer.value("error").toString().trimmed();
            if (why.isEmpty())
                why = tr("the gateway refused it.");
            failConnectorSignIn(why);
            return;
        }
        m_mcpOAuthSession = answer.value("session_id").toString();
        m_mcpOAuthAuthUrl = answer.value("auth_url").toString();
        const QUrl authUrl(m_mcpOAuthAuthUrl);
        const bool loopback = authUrl.scheme() == u"http"
                              && (authUrl.host() == u"127.0.0.1" || authUrl.host() == u"localhost"
                                  || authUrl.host() == u"::1");
        const bool schemeOk = authUrl.isValid() && (authUrl.scheme() == u"https" || loopback);
        const QUrlQuery query(authUrl);
        const QString redirectInUrl = query.queryItemValue(QStringLiteral("redirect_uri"), QUrl::FullyDecoded);
        if (!schemeOk || redirectInUrl != m_mcpOAuthRedirect) {
            failConnectorSignIn(tr("This gateway’s Hermes is too old to sign in to connectors from Lookout. Update Hermes on your computer, or sign in there."));
            return;
        }
        if (!m_browserOpener || !m_browserOpener(authUrl)) {
            failConnectorSignIn(tr("Couldn’t open the sign-in sheet. Try again."));
            return;
        }
        m_mcpOAuthPollsFailed = 0;
        m_mcpOAuthPoll.start();
        m_mcpOAuthTimeout.start();
        emit changed();
    });
}

void CapabilitiesPage::onMcpOAuthConnection() {
    while (QTcpSocket *socket = m_mcpOAuthServer.nextPendingConnection()) {
        if (++m_mcpOAuthConnections > 4 || !m_connectorSigningIn) {
            socket->abort();
            socket->deleteLater();
            continue;
        }
        auto *deadline = new QTimer(socket);
        deadline->setSingleShot(true);
        connect(deadline, &QTimer::timeout, socket, &QTcpSocket::abort);
        deadline->start(10000);
        connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
        connect(socket, &QTcpSocket::readyRead, this, [this, socket] {
            QByteArray head = socket->property("head").toByteArray() + socket->readAll();
            socket->setProperty("head", head);
            if (head.size() > 8192) {
                socket->abort();
                return;
            }
            if (!head.contains("\r\n\r\n"))
                return;
            const QList<QByteArray> line = head.left(head.indexOf("\r\n")).split(' ');
            const QByteArray body(
                "<!doctype html><meta charset=utf-8><title>Signed in</title>"
                "<body style=\"font-family:sans-serif;text-align:center;margin-top:20vh\">"
                "<h1>&#10003; Signed in</h1><p>Return to Lookout to finish connecting. You can close this tab.</p>");
            socket->write("HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\nCache-Control: no-store\r\n"
                          "Connection: close\r\nContent-Length: " + QByteArray::number(body.size()) + "\r\n\r\n" + body);
            socket->disconnectFromHost();
            if (line.size() < 2 || line.at(0) != "GET")
                return;
            const QUrl target(QString::fromLatin1(line.at(1)));
            const QUrlQuery query(target);
            if (target.path() != QLatin1String("/callback"))
                return;
            const QString code = query.queryItemValue(QStringLiteral("code"), QUrl::FullyDecoded);
            const QString error = query.queryItemValue(QStringLiteral("error"), QUrl::FullyDecoded);
            if (code.isEmpty() && error.isEmpty())
                return;
            mcpOAuthRelayCallback(code, error,
                                  query.queryItemValue(QStringLiteral("state"), QUrl::FullyDecoded),
                                  query.queryItemValue(QStringLiteral("iss"), QUrl::FullyDecoded));
        });
    }
}

void CapabilitiesPage::mcpOAuthRelayCallback(const QString &code, const QString &error, const QString &state,
                                             const QString &iss) {
    if (!m_connectorSigningIn || m_mcpOAuthSession.isEmpty() || m_mcpOAuthCallbackSent)
        return;
    if (code.isEmpty() && error.isEmpty())
        return;
    m_mcpOAuthCallbackSent = true;
    QJsonObject params{{"profile", m_mcpOAuthBot}, {"name", m_mcpOAuthKey}, {"session_id", m_mcpOAuthSession}};
    if (!code.isEmpty())
        params.insert(QStringLiteral("code"), code);
    if (!state.isEmpty())
        params.insert(QStringLiteral("state"), state);
    if (!error.isEmpty())
        params.insert(QStringLiteral("error"), error);
    if (!iss.isEmpty())
        params.insert(QStringLiteral("iss"), iss);
    m_client->call(QStringLiteral("mcp.servers.oauth.callback"), params);
}

void CapabilitiesPage::mcpOAuthPoll() {
    if (!m_connectorSigningIn || m_mcpOAuthSession.isEmpty() || !m_client)
        return;
    const int generation = m_mcpOAuthGeneration;
    m_client->call(QStringLiteral("mcp.servers.oauth.poll"),
                   QJsonObject{{"profile", m_mcpOAuthBot}, {"name", m_mcpOAuthKey}, {"session_id", m_mcpOAuthSession}},
                   [this, generation](const QJsonValue &result, const QJsonObject &error) {
        if (generation != m_mcpOAuthGeneration || !m_connectorSigningIn)
            return;
        if (!error.isEmpty()) {
            if (++m_mcpOAuthPollsFailed >= 3)
                failConnectorSignIn(tr("Lost the gateway while signing in. Try again."));
            return;
        }
        m_mcpOAuthPollsFailed = 0;
        const QJsonObject answer = result.toObject();
        if (answer.value("ok") == QJsonValue(false)) {
            QString why = answer.value("detail").toString().trimmed();
            if (why.isEmpty())
                why = answer.value("error").toString().trimmed();
            if (why.isEmpty())
                why = tr("The sign-in didn’t finish. Try again.");
            failConnectorSignIn(why);
            return;
        }
        const QString status = answer.value("status").toString();
        if (status == u"approved") {
            finishConnectorSignIn();
            return;
        }
        if (status == u"error") {
            QString why = answer.value("error_message").toString().trimmed();
            if (why.isEmpty())
                why = tr("The sign-in didn’t finish. Try again.");
            failConnectorSignIn(why);
        }
    });
}

void CapabilitiesPage::cancelConnectorSignIn(bool tellGateway) {
    const bool was = m_connectorSigningIn;
    const QString session = m_mcpOAuthSession;
    const QString bot = m_mcpOAuthBot;
    const QString key = m_mcpOAuthKey;
    ++m_mcpOAuthGeneration;
    m_mcpOAuthPoll.stop();
    m_mcpOAuthTimeout.stop();
    m_mcpOAuthServer.close();
    m_connectorSigningIn = false;
    m_mcpOAuthSession.clear();
    m_mcpOAuthRedirect.clear();
    m_mcpOAuthAuthUrl.clear();
    m_mcpOAuthBot.clear();
    m_mcpOAuthKey.clear();
    m_mcpOAuthName.clear();
    m_mcpOAuthCallbackSent = false;
    m_mcpOAuthPollsFailed = 0;
    m_mcpOAuthConnections = 0;
    if (tellGateway && m_client && !session.isEmpty()
            && m_client->status() == GatewayClient::Status::Connected)
        m_client->call(QStringLiteral("mcp.servers.oauth.cancel"),
                       QJsonObject{{"profile", bot}, {"name", key}, {"session_id", session}});
    if (was)
        emit changed();
}

void CapabilitiesPage::failConnectorSignIn(const QString &why) {
    const QString name = m_mcpOAuthName.isEmpty() ? m_connectorName : m_mcpOAuthName;
    cancelConnectorSignIn(true);
    emit notice(Diagnostics::failed(tr("Couldn’t Sign In to %1: %2").arg(name, why)));
}

void CapabilitiesPage::finishConnectorSignIn() {
    const QString bot = m_mcpOAuthBot;
    ++m_mcpOAuthGeneration;
    m_mcpOAuthPoll.stop();
    m_mcpOAuthTimeout.stop();
    m_mcpOAuthServer.close();
    m_connectorSigningIn = false;
    m_mcpOAuthSession.clear();
    m_mcpOAuthRedirect.clear();
    m_mcpOAuthAuthUrl.clear();
    m_mcpOAuthBot.clear();
    m_mcpOAuthKey.clear();
    m_mcpOAuthName.clear();
    m_mcpOAuthCallbackSent = false;
    m_mcpOAuthPollsFailed = 0;
    m_mcpOAuthConnections = 0;
    emit changed();
    m_client->call(QStringLiteral("reload.mcp"), QJsonObject{{"confirm", true}});
    load(bot, QStringLiteral("connectors"));
    if (m_connectorOpen && m_connectorOn && !m_connectorFromPlugin)
        loadConnectorTools();
}

// ---- A connector's Advanced page: read-only configuration, then logs

QString CapabilitiesPage::connectorConfigMissing() const {
    if (!m_connectorOpen)
        return {};
    const QString base = tr("This connector is not in your gateway’s configuration.");
    if (m_connectorPlugin.isEmpty())
        return base;
    return base + QLatin1Char(' ') + tr("It comes from the %1 plugin.").arg(m_connectorPlugin);
}

void CapabilitiesPage::openConnectorAdvanced() {
    if (!m_connectorOpen || !m_client || m_connectorAdvancedOpen)
        return;
    m_connectorAdvancedOpen = true;
    m_connectorConfigState = QStringLiteral("loading");
    m_connectorConfigText.clear();
    emit changed();
    loadConnectorConfig();
}

void CapabilitiesPage::closeConnectorAdvanced() {
    if (!m_connectorAdvancedOpen)
        return;
    if (m_connectorLogsOpen)
        closeConnectorLogs();
    ++m_connectorConfigGeneration;
    m_connectorAdvancedOpen = false;
    m_connectorConfigState.clear();
    m_connectorConfigText.clear();
    emit changed();
}

void CapabilitiesPage::retryConnectorConfig() {
    if (!m_connectorAdvancedOpen)
        return;
    loadConnectorConfig();
}

void CapabilitiesPage::loadConnectorConfig() {
    if (!m_connectorAdvancedOpen || !m_client)
        return;
    const int generation = ++m_connectorConfigGeneration;
    m_connectorConfigState = QStringLiteral("loading");
    m_connectorConfigText.clear();
    emit changed();
    const QString key = m_connectorKey;
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("profile"), m_bot);
    m_client->get(QStringLiteral("/api/config"), query, [this, generation, key](int status, const QByteArray &body) {
        if (generation != m_connectorConfigGeneration || !m_connectorAdvancedOpen)
            return;
        if (status != 200) {
            m_connectorConfigState = QStringLiteral("failed");
            emit changed();
            return;
        }
        const QJsonObject servers = QJsonDocument::fromJson(body).object().value("mcp_servers").toObject();
        if (!servers.contains(key)) {
            if (m_connectorRecoveryEntry.isEmpty()) {
                m_connectorConfigState = QStringLiteral("missing");
                m_connectorConfigText.clear();
                emit changed();
                return;
            }
            const QJsonObject masked = Capabilities::maskMcpEntry(m_connectorRecoveryEntry);
            m_connectorConfigText = QString::fromUtf8(QJsonDocument(masked).toJson(QJsonDocument::Indented));
            if (m_connectorConfigText.endsWith(QLatin1Char('\n')))
                m_connectorConfigText.chop(1);
            m_connectorConfigState = QStringLiteral("shown");
            emit changed();
            return;
        }
        const QJsonObject masked = Capabilities::maskMcpEntry(servers.value(key).toObject());
        m_connectorConfigText = QString::fromUtf8(QJsonDocument(masked).toJson(QJsonDocument::Indented));
        if (m_connectorConfigText.endsWith(QLatin1Char('\n')))
            m_connectorConfigText.chop(1);
        m_connectorConfigState = QStringLiteral("shown");
        emit changed();
    });
}

void CapabilitiesPage::copyConnectorConfig() {
    if (m_connectorConfigText.isEmpty())
        return;
    if (QClipboard *clipboard = QGuiApplication::clipboard())
        clipboard->setText(m_connectorConfigText);
}

void CapabilitiesPage::openConnectorLogs() {
    if (!m_connectorAdvancedOpen || !m_client || m_connectorLogsOpen)
        return;
    m_connectorLogsOpen = true;
    m_connectorLogsLines.clear();
    m_connectorLogsState = QStringLiteral("loading");
    m_connectorLogsStale = false;
    m_connectorLogsFailures = 0;
    m_connectorLogsInFlight = false;
    ++m_connectorLogsGeneration;
    m_connectorLogsBot = m_bot;
    m_connectorLogsName = m_connectorKey;
    m_connectorLogsIsStdio = !m_connectorIsUrl;
    m_connectorLogsPoll.setInterval(m_connectorLogsNormalMs);
    emit changed();
    loadConnectorLogs();
    if (m_connectorLogsOpen)
        m_connectorLogsPoll.start();
}

void CapabilitiesPage::closeConnectorLogs() {
    if (!m_connectorLogsOpen)
        return;
    stopConnectorLogs();
    m_connectorLogsOpen = false;
    m_connectorLogsLines.clear();
    m_connectorLogsState.clear();
    m_connectorLogsStale = false;
    m_connectorLogsFailures = 0;
    m_connectorLogsBot.clear();
    m_connectorLogsName.clear();
    emit changed();
}

void CapabilitiesPage::retryConnectorLogs() {
    if (!m_connectorLogsOpen)
        return;
    m_connectorLogsFailures = 0;
    m_connectorLogsStale = false;
    m_connectorLogsState = QStringLiteral("loading");
    m_connectorLogsPoll.setInterval(m_connectorLogsNormalMs);
    emit changed();
    loadConnectorLogs();
    if (m_connectorLogsOpen)
        m_connectorLogsPoll.start();
}

void CapabilitiesPage::copyConnectorLogs() {
    if (m_connectorLogsLines.isEmpty())
        return;
    if (QClipboard *clipboard = QGuiApplication::clipboard())
        clipboard->setText(m_connectorLogsLines.join(QLatin1Char('\n')));
}

void CapabilitiesPage::stopConnectorLogs() {
    m_connectorLogsPoll.stop();
    ++m_connectorLogsGeneration;
    m_connectorLogsInFlight = false;
}

void CapabilitiesPage::loadConnectorLogs() {
    if (!m_connectorLogsOpen || m_connectorLogsInFlight || !m_client)
        return;
    m_connectorLogsInFlight = true;
    if (m_connectorLogsIsStdio)
        loadConnectorLogsFrom(QStringLiteral("mcp"), false);
    else
        loadConnectorLogsFrom(QStringLiteral("agent"), true);
}

void CapabilitiesPage::loadConnectorLogsFrom(const QString &file, bool agent) {
    const int generation = m_connectorLogsGeneration;
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("file"), file);
    query.addQueryItem(QStringLiteral("lines"), agent ? QStringLiteral("300") : QStringLiteral("500"));
    if (agent)
        query.addQueryItem(QStringLiteral("search"), m_connectorLogsName);
    query.addQueryItem(QStringLiteral("profile"), m_connectorLogsBot);
    m_client->get(QStringLiteral("/api/logs"), query, [this, generation, agent](int status, const QByteArray &body) {
        if (generation != m_connectorLogsGeneration || !m_connectorLogsOpen)
            return;
        if (!agent && status == 200) {
            const QJsonArray lines = QJsonDocument::fromJson(body).object().value("lines").toArray();
            const QString marker = QStringLiteral("===== starting MCP server '%1' =====").arg(m_connectorLogsName);
            bool found = false;
            for (const QJsonValue &value : lines) {
                QString copy = value.toString();
                while (copy.endsWith(QLatin1Char('\n')) || copy.endsWith(QLatin1Char('\r')))
                    copy.chop(1);
                if (copy == marker) {
                    found = true;
                    break;
                }
            }
            if (!found) {
                loadConnectorLogsFrom(QStringLiteral("agent"), true);
                return;
            }
        }
        applyConnectorLogs(status, body, agent);
    });
}

void CapabilitiesPage::applyConnectorLogs(int status, const QByteArray &body, bool agent) {
    if (status == 400 || status == 404) {
        m_connectorLogsInFlight = false;
        m_connectorLogsLines.clear();
        m_connectorLogsState = QStringLiteral("unsupported");
        m_connectorLogsStale = false;
        m_connectorLogsPoll.stop();
        emit changed();
        return;
    }
    if (status != 200) {
        m_connectorLogsInFlight = false;
        ++m_connectorLogsFailures;
        if (m_connectorLogsLines.isEmpty()) {
            m_connectorLogsState = QStringLiteral("failed");
        } else {
            m_connectorLogsState = QStringLiteral("shown");
            m_connectorLogsStale = true;
        }
        if (m_connectorLogsFailures >= 5)
            m_connectorLogsPoll.setInterval(m_connectorLogsSlowMs);
        if (m_connectorLogsPoll.isActive())
            m_connectorLogsPoll.start();
        emit changed();
        return;
    }
    const QJsonObject root = QJsonDocument::fromJson(body).object();
    QStringList raw;
    for (const QJsonValue &value : root.value("lines").toArray())
        raw << value.toString();
    const QStringList source = agent ? raw : Capabilities::mcpLogSection(raw, m_connectorLogsName);
    QStringList display;
    for (const QString &line : source) {
        QString text = line;
        while (text.endsWith(QLatin1Char('\n')) || text.endsWith(QLatin1Char('\r')))
            text.chop(1);
        text = Capabilities::maskMcpText(text);
        if (text.size() > 2000)
            text = text.left(2000) + QStringLiteral("…");
        display << text;
    }
    if (display.size() > 500)
        display = display.mid(display.size() - 500);
    m_connectorLogsLines = display;
    m_connectorLogsState = QStringLiteral("shown");
    m_connectorLogsStale = false;
    m_connectorLogsFailures = 0;
    m_connectorLogsInFlight = false;
    if (m_connectorLogsPoll.interval() != m_connectorLogsNormalMs) {
        m_connectorLogsPoll.setInterval(m_connectorLogsNormalMs);
        if (m_connectorLogsPoll.isActive())
            m_connectorLogsPoll.start();
    }
    emit changed();
}

// ---- Tools: the list's sort and All Tools, then a toolset's page and setup (HQ's spec 3x-capabilities §4)

void CapabilitiesPage::setSavedSettings(const QJsonObject &saved) {
    const QString sort = saved.value("tools").toObject().value("sort").toString();
    const QString chosen = sort == u"az" ? QStringLiteral("az") : QStringLiteral("most");
    if (chosen == m_toolsSortSaved)
        return;
    m_toolsSortSaved = chosen;
    emit changed();
}

QJsonObject CapabilitiesPage::savedSettings() const {
    return QJsonObject{{"tools", QJsonObject{{"sort", m_toolsSortSaved}}}};
}

QString CapabilitiesPage::toolsSort() const {
    if (!m_toolUsageAvailable.value(m_bot, false))
        return QStringLiteral("az");
    return m_toolsSortSaved == u"az" ? QStringLiteral("az") : QStringLiteral("most");
}

bool CapabilitiesPage::toolsUsageAvailable() const {
    return m_toolUsageAvailable.value(m_bot, false);
}

void CapabilitiesPage::setToolsSort(const QString &sort) {
    if (sort != u"most" && sort != u"az")
        return;
    if (sort == u"most" && !m_toolUsageAvailable.value(m_bot, false))
        return;
    if (sort == m_toolsSortSaved)
        return;
    m_toolsSortSaved = sort;
    emit settingsChanged();
    rebuildToolsList(m_bot);
    show_();
}

void CapabilitiesPage::rebuildToolsList(const QString &bot) {
    if (!m_toolRaw.contains(bot))
        return;
    const bool available = m_toolUsageAvailable.value(bot, false);
    const QString sort = available && m_toolsSortSaved == u"most" ? QStringLiteral("most") : QStringLiteral("az");
    m_lists.insert(bot + QStringLiteral("/tools"),
                   Capabilities::toolsets(m_toolRaw.value(bot), m_toolUsage.value(bot), sort));
    if (bot == m_bot && m_toolOpen)
        syncToolPage();
}

void CapabilitiesPage::loadToolUsage(const QString &bot) {
    if (!m_client || m_client->status() != GatewayClient::Status::Connected || bot.isEmpty())
        return;
    m_toolUsageAt.insert(bot, QDateTime::currentMSecsSinceEpoch());
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("days"), QStringLiteral("365"));
    query.addQueryItem(QStringLiteral("profile"), bot);
    m_client->get(QStringLiteral("/api/analytics/usage"), query, [this, bot](int status, const QByteArray &body) {
        const QJsonDocument doc = QJsonDocument::fromJson(body);
        const bool ok = status == 200 && doc.isObject() && doc.object().contains("tools");
        m_toolUsageAvailable.insert(bot, ok);
        m_toolUsage.insert(bot, ok ? Capabilities::toolUsage(doc.object().value("tools").toArray()) : QHash<QString, qint64>{});
        m_toolUsageAt.insert(bot, QDateTime::currentMSecsSinceEpoch());
        if (m_toolRaw.contains(bot)) {
            rebuildToolsList(bot);
            if (bot == m_bot)
                show_();
        }
    });
}

bool CapabilitiesPage::toolsAllOn() const {
    const QList<Capabilities::Item> list = m_lists.value(m_bot + QStringLiteral("/tools"));
    if (list.isEmpty())
        return false;
    QHash<QString, bool> pending;
    for (const Write &w : m_queue)
        if (w.bot == m_bot && w.tab == u"tools")
            pending.insert(w.key, w.on);
    for (const Capabilities::Item &item : list) {
        const bool on = pending.contains(item.key) ? pending.value(item.key) : item.on;
        if (!on)
            return false;
    }
    return true;
}

void CapabilitiesPage::toggleAllTools(bool on) {
    if (m_tab != u"tools" || m_client->status() != GatewayClient::Status::Connected)
        return;
    if (!on) {
        const QList<Capabilities::Item> list = m_lists.value(slot());
        const bool anyOn = std::any_of(list.begin(), list.end(), [](const Capabilities::Item &item) { return item.on; });
        if (anyOn) {
            m_allToolsConfirmOpen = true;
            emit changed();
        }
        return;
    }
    QHash<QString, bool> pending;
    for (const Write &w : m_queue)
        if (w.bot == m_bot && w.tab == u"tools")
            pending.insert(w.key, w.on);
    bool added = false;
    for (const Capabilities::Item &item : m_lists.value(slot())) {
        const bool current = pending.contains(item.key) ? pending.value(item.key) : item.on;
        if (!current && !item.key.isEmpty()) {
            m_queue << Write{m_bot, QStringLiteral("tools"), item.key, true, true};
            added = true;
        }
    }
    m_allToolsConfirmOpen = false;
    if (added)
        next();
    show_();
}

void CapabilitiesPage::confirmAllToolsOff() {
    if (!m_allToolsConfirmOpen)
        return;
    m_allToolsConfirmOpen = false;
    QHash<QString, bool> pending;
    for (const Write &w : m_queue)
        if (w.bot == m_bot && w.tab == u"tools")
            pending.insert(w.key, w.on);
    bool added = false;
    for (const Capabilities::Item &item : m_lists.value(slot())) {
        const bool current = pending.contains(item.key) ? pending.value(item.key) : item.on;
        if (current && !item.key.isEmpty()) {
            m_queue << Write{m_bot, QStringLiteral("tools"), item.key, false, true};
            added = true;
        }
    }
    if (added)
        next();
    show_();
}

void CapabilitiesPage::cancelAllToolsOff() {
    if (!m_allToolsConfirmOpen)
        return;
    m_allToolsConfirmOpen = false;
    emit changed();
}

QString CapabilitiesPage::toolTitle() const {
    for (const Capabilities::Item &item : m_lists.value(m_bot + QStringLiteral("/tools")))
        if (item.key == m_toolKey)
            return item.title;
    return m_toolKey;
}

QString CapabilitiesPage::toolDescription() const {
    for (const Capabilities::Item &item : m_lists.value(m_bot + QStringLiteral("/tools")))
        if (item.key == m_toolKey)
            return item.description.isEmpty() ? tr("No description.") : item.description;
    return tr("No description.");
}

bool CapabilitiesPage::toolOn() const {
    for (const Capabilities::Item &item : m_lists.value(m_bot + QStringLiteral("/tools")))
        if (item.key == m_toolKey) {
            bool on = item.on;
            bool pending = false;
            for (const Write &w : m_queue)
                if (w.bot == m_bot && w.tab == u"tools" && w.key == m_toolKey) {
                    on = w.on;
                    pending = true;
                }
            return pending ? on : item.on;
        }
    return false;
}

bool CapabilitiesPage::toolNeedsKeys() const {
    for (const Capabilities::Item &item : m_lists.value(m_bot + QStringLiteral("/tools")))
        if (item.key == m_toolKey)
            return item.warn == tr("Needs keys");
    return false;
}

QVariantList CapabilitiesPage::toolToolRows() const {
    QStringList names;
    for (const Capabilities::Item &item : m_lists.value(m_bot + QStringLiteral("/tools")))
        if (item.key == m_toolKey)
            names = item.toolNames;
    const QHash<QString, qint64> usage = m_toolUsage.value(m_bot);
    QList<QPair<QString, qint64>> rows;
    for (const QString &name : std::as_const(names))
        rows.append({name, usage.value(name)});
    std::sort(rows.begin(), rows.end(), [](const auto &a, const auto &b) {
        if (a.second != b.second)
            return a.second > b.second;
        return a.first.compare(b.first, Qt::CaseInsensitive) < 0;
    });
    QVariantList out;
    for (const auto &row : rows)
        out << QVariantMap{{"name", row.first}, {"count", row.second}, {"countText", row.second > 0 ? QStringLiteral("×") + Capabilities::compact(row.second) : QString()}};
    return out;
}

int CapabilitiesPage::toolHiddenCount() const {
    return m_toolShowAll ? 0 : qMax(0, int(toolToolRows().size()) - 30);
}

void CapabilitiesPage::showAllToolTools() {
    if (m_toolShowAll)
        return;
    m_toolShowAll = true;
    emit changed();
}

void CapabilitiesPage::openTool(const QString &key) {
    if (key.isEmpty())
        return;
    const QList<Capabilities::Item> list = m_lists.value(slot());
    if (std::none_of(list.begin(), list.end(), [&](const Capabilities::Item &i) { return i.key == key; }))
        return;
    ++m_toolGeneration;
    ++m_toolSetupGeneration;
    ++m_toolModelsGeneration;
    ++m_terminalGeneration;
    if (m_toolKeyEditorOpen)
        closeToolKeyEditor();
    m_toolOpen = true;
    m_toolKey = key;
    m_toolShowAll = false;
    m_toolSetupState.clear();
    m_toolHasCategory = false;
    m_toolProviders.clear();
    m_toolActiveProvider.clear();
    m_toolExpandedProvider.clear();
    m_toolSelectingProvider.clear();
    m_toolActiveSearch.clear();
    m_toolActiveExtract.clear();
    m_toolNousNotice = false;
    m_toolNousNoticeText.clear();
    m_toolSetupNoticeTitle.clear();
    m_toolSetupNoticeText.clear();
    m_toolSetupNoticeFailed = false;
    m_toolPostSetupKey.clear();
    m_toolModels.clear();
    m_toolModelsProvider.clear();
    m_toolModelsCurrent.clear();
    m_toolSelectingModel.clear();
    m_terminalBackends.clear();
    m_terminalState.clear();
    m_terminalSelecting.clear();
    m_terminalConfirmOpen = false;
    emit changed();
    loadToolSetup();
    if (key == u"terminal")
        loadTerminalBackends();
}

void CapabilitiesPage::closeTool() {
    if (!m_toolOpen)
        return;
    ++m_toolGeneration;
    ++m_toolSetupGeneration;
    ++m_toolModelsGeneration;
    ++m_terminalGeneration;
    if (m_toolKeyEditorOpen)
        closeToolKeyEditor();
    m_toolOpen = false;
    m_toolKey.clear();
    m_toolShowAll = false;
    m_toolSetupState.clear();
    m_toolHasCategory = false;
    m_toolProviders.clear();
    m_toolActiveProvider.clear();
    m_toolExpandedProvider.clear();
    m_toolSelectingProvider.clear();
    m_toolActiveSearch.clear();
    m_toolActiveExtract.clear();
    m_toolNousNotice = false;
    m_toolNousNoticeText.clear();
    m_toolSetupNoticeTitle.clear();
    m_toolSetupNoticeText.clear();
    m_toolSetupNoticeFailed = false;
    m_toolPostSetupKey.clear();
    m_toolModels.clear();
    m_toolModelsProvider.clear();
    m_toolModelsCurrent.clear();
    m_toolSelectingModel.clear();
    m_terminalBackends.clear();
    m_terminalState.clear();
    m_terminalSelecting.clear();
    m_terminalConfirmOpen = false;
    emit changed();
}

void CapabilitiesPage::syncToolPage() {
    if (!m_toolOpen)
        return;
    emit changed();
}

void CapabilitiesPage::retryToolSetup() {
    if (!m_toolOpen)
        return;
    loadToolSetup();
    if (m_toolKey == u"terminal")
        loadTerminalBackends();
}

void CapabilitiesPage::toolSetupDone(const QString &title, const QString &text, bool failed) {
    m_toolSetupNoticeTitle = title;
    m_toolSetupNoticeText = text;
    m_toolSetupNoticeFailed = failed;
    emit changed();
}

void CapabilitiesPage::loadToolSetup() {
    if (!m_client || !m_toolOpen || m_client->status() != GatewayClient::Status::Connected)
        return;
    const int generation = ++m_toolSetupGeneration;
    m_toolSetupState = QStringLiteral("loading");
    m_toolProviders.clear();
    m_toolActiveProvider.clear();
    m_toolActiveSearch.clear();
    m_toolActiveExtract.clear();
    m_toolPostSetupKey.clear();
    m_toolModels.clear();
    m_toolModelsProvider.clear();
    emit changed();
    const QString bot = m_bot;
    const QString key = m_toolKey;
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("profile"), bot);
    m_client->get(QStringLiteral("/api/tools/toolsets/%1/config").arg(QString::fromLatin1(QUrl::toPercentEncoding(key))), query,
                  [this, generation, bot, key](int status, const QByteArray &body) {
        if (generation != m_toolSetupGeneration || !m_toolOpen || m_toolKey != key || m_bot != bot)
            return;
        if (status == 404) {
            m_toolSetupState = QStringLiteral("unsupported");
            emit changed();
            return;
        }
        if (status != 200) {
            m_toolSetupState = QStringLiteral("failed");
            emit changed();
            return;
        }
        const QJsonObject answer = QJsonDocument::fromJson(body).object();
        readToolSetup(answer);
    });
}

void CapabilitiesPage::readToolSetup(const QJsonObject &answer) {
    m_toolHasCategory = answer.value("has_category").toBool();
    m_toolProviders.clear();
    const QJsonArray providers = answer.value("providers").toArray();
    for (const QJsonValue &value : providers) {
        const QJsonObject row = value.toObject();
        ToolProviderState state;
        state.name = row.value("name").toString();
        if (state.name.isEmpty())
            continue;
        state.badge = row.value("badge").toString();
        state.tag = row.value("tag").toString();
        state.status = row.value("status").toString();
        state.postSetup = row.value("post_setup").toString();
        state.webBackend = row.value("web_backend").toString();
        state.isActive = row.value("is_active").toBool();
        state.requiresNousAuth = row.value("requires_nous_auth").toBool();
        for (const QJsonValue &cap : row.value("capabilities").toArray())
            state.capabilities << cap.toString();
        for (const QJsonValue &envValue : row.value("env_vars").toArray()) {
            const QJsonObject env = envValue.toObject();
            const QString envKey = env.value("key").toString();
            if (envKey.isEmpty())
                continue;
            const QString initial = env.value("default").isString() ? env.value("default").toString() : QString();
            const QString placeholder = !initial.isEmpty() && Capabilities::maskMcpText(initial) == initial ? initial : QString();
            state.envVars << QVariantMap{{"key", envKey},
                                         {"prompt", env.value("prompt").toString(envKey)},
                                         {"url", env.value("url").toString()},
                                         {"isSet", env.value("is_set").toBool()},
                                         {"placeholder", placeholder}};
        }
        m_toolProviders << state;
    }
    m_toolActiveProvider = answer.value("active_provider").toString();
    if (m_toolActiveProvider.isEmpty())
        for (const ToolProviderState &provider : std::as_const(m_toolProviders))
            if (provider.isActive) {
                m_toolActiveProvider = provider.name;
                break;
            }
    if (m_toolActiveProvider.isEmpty() && !m_toolProviders.isEmpty())
        m_toolActiveProvider = m_toolProviders.first().name;
    m_toolActiveSearch = answer.value("active_search_backend").toString();
    m_toolActiveExtract = answer.value("active_extract_backend").toString();
    if (m_toolExpandedProvider.isEmpty()
            || std::none_of(m_toolProviders.begin(), m_toolProviders.end(), [&](const ToolProviderState &p) { return p.name == m_toolExpandedProvider; }))
        m_toolExpandedProvider = m_toolActiveProvider;
    if (m_toolExpandedProvider.isEmpty() && !m_toolProviders.isEmpty())
        m_toolExpandedProvider = m_toolProviders.first().name;
    m_toolPostSetupKey.clear();
    for (const ToolProviderState &provider : std::as_const(m_toolProviders))
        if (provider.name == m_toolExpandedProvider)
            m_toolPostSetupKey = provider.postSetup;
    m_toolSetupState = QStringLiteral("shown");
    emit changed();
    if (!m_toolExpandedProvider.isEmpty())
        loadToolModels(m_toolExpandedProvider);
}

QVariantList CapabilitiesPage::toolProviders() const {
    QVariantList out;
    for (const ToolProviderState &provider : m_toolProviders) {
        QVariantList caps;
        for (const QString &cap : provider.capabilities)
            caps << cap;
        out << QVariantMap{{"name", provider.name}, {"badge", provider.badge}, {"tag", provider.tag},
                           {"status", provider.status}, {"statusWords", Capabilities::toolProviderStatus(provider.status)},
                           {"isActive", provider.isActive},
                           {"isCurrent", provider.name == m_toolActiveProvider},
                           {"isExpanded", provider.name == m_toolExpandedProvider},
                           {"needsKeys", provider.status == u"needs_keys"},
                           {"needsSetup", provider.status == u"needs_setup" || provider.status == u"needs_auth"},
                           {"postSetup", provider.postSetup}, {"requiresNousAuth", provider.requiresNousAuth},
                           {"capabilities", caps}, {"webBackend", provider.webBackend},
                           {"useSearch", !provider.webBackend.isEmpty() && provider.webBackend == m_toolActiveSearch},
                           {"useExtract", !provider.webBackend.isEmpty() && provider.webBackend == m_toolActiveExtract},
                           {"isSelecting", provider.name == m_toolSelectingProvider}};
    }
    return out;
}

QString CapabilitiesPage::toolNoProviderNote() const {
    if (m_toolSetupState != u"shown")
        return {};
    if (!m_toolHasCategory)
        return tr("This toolset has no provider options — enable it and it works with your current setup.");
    if (m_toolProviders.isEmpty())
        return tr("No providers are available for this toolset right now.");
    return {};
}

QString CapabilitiesPage::toolSearchFooter() const {
    if (m_toolSetupState != u"shown" || m_toolKey != u"web")
        return {};
    return tr("Search: %1 · Extract: %2")
        .arg(m_toolActiveSearch.isEmpty() ? tr("not set") : m_toolActiveSearch,
             m_toolActiveExtract.isEmpty() ? tr("not set") : m_toolActiveExtract);
}

QVariantList CapabilitiesPage::toolKeys() const {
    QVariantList out;
    for (const ToolProviderState &provider : m_toolProviders)
        if (provider.name == m_toolExpandedProvider)
            return provider.envVars;
    return out;
}

QString CapabilitiesPage::toolKeyEditPlaceholder() const {
    if (m_toolKeyEditDefault.isEmpty())
        return {};
    return Capabilities::maskMcpText(m_toolKeyEditDefault) == m_toolKeyEditDefault ? m_toolKeyEditDefault : QString();
}

bool CapabilitiesPage::toolPostSetupReady() const {
    for (const ToolProviderState &provider : m_toolProviders)
        if (provider.name == m_toolExpandedProvider)
            return provider.status == u"ready";
    return false;
}

void CapabilitiesPage::expandToolProvider(const QString &name) {
    if (name.isEmpty())
        return;
    if (std::none_of(m_toolProviders.begin(), m_toolProviders.end(), [&](const ToolProviderState &p) { return p.name == name; }))
        return;
    if (name == m_toolExpandedProvider)
        return;
    m_toolExpandedProvider = name;
    m_toolPostSetupKey.clear();
    for (const ToolProviderState &provider : std::as_const(m_toolProviders))
        if (provider.name == m_toolExpandedProvider)
            m_toolPostSetupKey = provider.postSetup;
    if (m_toolKeyEditorOpen)
        closeToolKeyEditor();
    emit changed();
    loadToolModels(name);
}

void CapabilitiesPage::sendToolProvider(const QString &name, const QString &capability) {
    if (!m_client || !m_toolOpen || m_client->status() != GatewayClient::Status::Connected || !m_toolSelectingProvider.isEmpty())
        return;
    const ToolProviderState *provider = nullptr;
    for (const ToolProviderState &row : std::as_const(m_toolProviders))
        if (row.name == name)
            provider = &row;
    if (!provider)
        return;
    const bool webCap = !capability.isEmpty() && (capability == u"search" || capability == u"extract");
    if (!capability.isEmpty() && !webCap)
        return;
    if (webCap && capability == u"search" && m_toolActiveSearch == provider->webBackend)
        return;
    if (webCap && capability == u"extract" && m_toolActiveExtract == provider->webBackend)
        return;
    if (!webCap && name == m_toolActiveProvider)
        return;
    const QString bot = m_bot;
    const QString key = m_toolKey;
    const QString previousActive = m_toolActiveProvider;
    const QString previousSearch = m_toolActiveSearch;
    const QString previousExtract = m_toolActiveExtract;
    const QList<ToolProviderState> previousProviders = m_toolProviders;
    m_toolSelectingProvider = name;
    m_toolNousNotice = false;
    m_toolNousNoticeText.clear();
    if (webCap) {
        if (capability == u"search")
            m_toolActiveSearch = provider->webBackend;
        else
            m_toolActiveExtract = provider->webBackend;
    } else {
        m_toolActiveProvider = name;
        m_toolExpandedProvider = name;
        m_toolPostSetupKey = provider->postSetup;
        for (ToolProviderState &row : m_toolProviders)
            row.isActive = row.name == name;
    }
    emit changed();
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("profile"), bot);
    QJsonObject body{{"provider", name}};
    if (webCap)
        body.insert(QStringLiteral("capability"), capability);
    const int generation = m_toolGeneration;
    m_client->send("PUT", QStringLiteral("/api/tools/toolsets/%1/provider").arg(QString::fromLatin1(QUrl::toPercentEncoding(key))),
                   query, body, [this, generation, name, bot, key, capability, previousActive, previousSearch, previousExtract](
                   int status, const QByteArray &bodyBytes) {
        if (generation != m_toolGeneration || !m_toolOpen || m_toolKey != key || m_bot != bot)
            return;
        m_toolSelectingProvider.clear();
        const QJsonObject answer = QJsonDocument::fromJson(bodyBytes).object();
        const bool ok = status == 200 && answer.value("ok") != QJsonValue(false);
        if (!ok) {
            const QString detail = answer.value("detail").toString();
            emit notice(Diagnostics::failed(tr("Couldn’t Select %1: %2")
                                                .arg(name, status == 0 ? tr("Your gateway didn't answer.")
                                                     : !detail.isEmpty() ? detail : tr("the gateway refused it."))));
            emit changed();
            // Re-read what the gateway has now.
            m_toolExpandedProvider = name;
            loadToolSetup();
            return;
        }
        if (answer.value("needs_nous_auth").toBool()) {
            m_toolNousNotice = true;
            m_toolNousNoticeText = tr("%1 is saved but will only work once you sign in with your Nous account.").arg(name);
        }
        emit changed();
        loadToolSetup();
        load(bot, QStringLiteral("tools"));
        Q_UNUSED(capability)
        Q_UNUSED(previousActive)
        Q_UNUSED(previousSearch)
        Q_UNUSED(previousExtract)
    });
}

void CapabilitiesPage::selectToolProvider(const QString &name) {
    sendToolProvider(name, {});
}

void CapabilitiesPage::selectToolCapability(const QString &name, const QString &capability) {
    sendToolProvider(name, capability);
}

void CapabilitiesPage::openToolKeyEditor(const QString &key) {
    if (!m_toolOpen || key.isEmpty())
        return;
    for (const ToolProviderState &provider : m_toolProviders)
        if (provider.name == m_toolExpandedProvider)
            for (const QVariant &value : provider.envVars) {
                const QVariantMap row = value.toMap();
                if (row.value("key").toString() != key)
                    continue;
                m_toolKeyEditorOpen = true;
                m_toolKeyEditKey = key;
                m_toolKeyEditPrompt = row.value("prompt").toString();
                m_toolKeyEditUrl = row.value("url").toString();
                m_toolKeyEditIsSet = row.value("isSet").toBool();
                m_toolKeyEditValue.clear();
                m_toolKeyError.clear();
                m_toolKeyEditDefault.clear();
                emit changed();
                return;
            }
}

void CapabilitiesPage::closeToolKeyEditor() {
    if (!m_toolKeyEditorOpen && m_toolKeyEditKey.isEmpty())
        return;
    m_toolKeyEditorOpen = false;
    m_toolKeyEditKey.clear();
    m_toolKeyEditPrompt.clear();
    m_toolKeyEditUrl.clear();
    m_toolKeyEditValue.clear();
    m_toolKeyEditIsSet = false;
    m_toolKeyError.clear();
    ++m_toolKeyGeneration;
    emit changed();
}

void CapabilitiesPage::setToolKeyValue(const QString &value) {
    if (value == m_toolKeyEditValue)
        return;
    m_toolKeyEditValue = value;
    m_toolKeyError.clear();
    emit changed();
}

void CapabilitiesPage::saveToolKey() {
    if (!m_client || !m_toolKeyEditorOpen || m_toolKeyBusy || m_client->status() != GatewayClient::Status::Connected)
        return;
    const QString value = m_toolKeyEditValue.trimmed();
    if (value.isEmpty())
        return;
    const QString key = m_toolKeyEditKey;
    const QString bot = m_bot;
    const int generation = ++m_toolKeyGeneration;
    m_toolKeyBusy = true;
    m_toolKeyError.clear();
    emit changed();
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("profile"), bot);
    m_client->send("PUT", QStringLiteral("/api/env"), query, QJsonObject{{"key", key}, {"value", value}},
                   [this, generation, bot](int status, const QByteArray &body) {
        if (generation != m_toolKeyGeneration)
            return;
        m_toolKeyBusy = false;
        const QJsonObject answer = QJsonDocument::fromJson(body).object();
        if (status != 200 || answer.value("ok") == QJsonValue(false)) {
            const QString detail = answer.value("detail").toString();
            m_toolKeyError = !detail.isEmpty() ? detail
                             : status == 0 ? tr("Your gateway didn't answer.")
                             : tr("The gateway answered %1.").arg(status);
            emit changed();
            return;
        }
        m_toolKeyEditorOpen = false;
        m_toolKeyEditKey.clear();
        m_toolKeyEditPrompt.clear();
        m_toolKeyEditUrl.clear();
        m_toolKeyEditValue.clear();
        m_toolKeyEditIsSet = false;
        emit changed();
        loadToolSetup();
        load(bot, QStringLiteral("tools"));
    });
}

void CapabilitiesPage::removeToolKey() {
    if (!m_client || !m_toolKeyEditorOpen || m_toolKeyBusy || !m_toolKeyEditIsSet
            || m_client->status() != GatewayClient::Status::Connected)
        return;
    const QString key = m_toolKeyEditKey;
    const QString bot = m_bot;
    const int generation = ++m_toolKeyGeneration;
    m_toolKeyBusy = true;
    m_toolKeyError.clear();
    emit changed();
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("profile"), bot);
    m_client->send("DELETE", QStringLiteral("/api/env"), query, QJsonObject{{"key", key}},
                   [this, generation, bot](int status, const QByteArray &body) {
        if (generation != m_toolKeyGeneration)
            return;
        m_toolKeyBusy = false;
        const QJsonObject answer = QJsonDocument::fromJson(body).object();
        if ((status != 200 && status != 404) || answer.value("ok") == QJsonValue(false)) {
            const QString detail = answer.value("detail").toString();
            m_toolKeyError = !detail.isEmpty() ? detail
                             : status == 0 ? tr("Your gateway didn't answer.")
                             : tr("The gateway answered %1.").arg(status);
            emit changed();
            return;
        }
        m_toolKeyEditorOpen = false;
        m_toolKeyEditKey.clear();
        m_toolKeyEditPrompt.clear();
        m_toolKeyEditUrl.clear();
        m_toolKeyEditValue.clear();
        m_toolKeyEditIsSet = false;
        emit changed();
        loadToolSetup();
        load(bot, QStringLiteral("tools"));
    });
}

void CapabilitiesPage::runToolPostSetup() {
    if (!m_client || !m_toolOpen || m_toolPostSetupRunning || m_toolSetupState != u"shown"
            || m_client->status() != GatewayClient::Status::Connected)
        return;
    QString postKey;
    for (const ToolProviderState &provider : m_toolProviders)
        if (provider.name == m_toolExpandedProvider)
            postKey = provider.postSetup;
    if (postKey.isEmpty())
        return;
    const QString bot = m_bot;
    const QString key = m_toolKey;
    const int generation = ++m_toolPostSetupGeneration;
    m_toolPostSetupBot = bot;
    m_toolPostSetupKey = postKey;
    m_toolPostSetupRunning = true;
    m_toolPostSetupLastLine.clear();
    m_toolPostSetupPollsFailed = 0;
    m_toolSetupNoticeTitle.clear();
    m_toolSetupNoticeText.clear();
    m_toolSetupNoticeFailed = false;
    emit changed();
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("profile"), bot);
    m_client->post(QStringLiteral("/api/tools/toolsets/%1/post-setup").arg(QString::fromLatin1(QUrl::toPercentEncoding(key))),
                   query, QJsonObject{{"key", postKey}}, [this, generation, postKey](int status, const QByteArray &body) {
        if (generation != m_toolPostSetupGeneration)
            return;
        const QJsonObject answer = QJsonDocument::fromJson(body).object();
        if (status != 200 || answer.value("ok") == QJsonValue(false)) {
            m_toolPostSetupRunning = false;
            const QString detail = answer.value("detail").toString();
            toolSetupDone(tr("Setup finished with errors"),
                          tr("Setting up %1 did not finish. Run it again, or check Hermes on your computer.").arg(postKey), true);
            if (!detail.isEmpty())
                m_toolSetupNoticeText += QLatin1Char(' ') + detail;
            emit changed();
            return;
        }
        m_toolPostSetupPoll.start();
        pollToolPostSetup();
    });
}

void CapabilitiesPage::pollToolPostSetup() {
    if (!m_client || !m_toolPostSetupRunning || m_toolPostSetupBot.isEmpty())
        return;
    const int generation = m_toolPostSetupGeneration;
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("lines"), QStringLiteral("300"));
    query.addQueryItem(QStringLiteral("profile"), m_toolPostSetupBot);
    m_client->get(QStringLiteral("/api/actions/tools-post-setup/status"), query,
                  [this, generation](int status, const QByteArray &body) {
        if (generation != m_toolPostSetupGeneration || !m_toolPostSetupRunning)
            return;
        if (status != 200) {
            if (++m_toolPostSetupPollsFailed >= 5) {
                m_toolPostSetupPoll.stop();
                m_toolPostSetupRunning = false;
                toolSetupDone(tr("Setup finished with errors"),
                              tr("Setting up %1 did not finish. Run it again, or check Hermes on your computer.")
                                  .arg(m_toolPostSetupKey), true);
            }
            return;
        }
        m_toolPostSetupPollsFailed = 0;
        const QJsonObject answer = QJsonDocument::fromJson(body).object();
        QStringList lines;
        for (const QJsonValue &value : answer.value("lines").toArray()) {
            QString line = value.toString();
            while (line.endsWith(QLatin1Char('\n')) || line.endsWith(QLatin1Char('\r')))
                line.chop(1);
            if (!line.isEmpty())
                lines << Capabilities::maskMcpText(line);
        }
        if (!lines.isEmpty())
            m_toolPostSetupLastLine = lines.last();
        if (answer.value("running").toBool()) {
            emit changed();
            return;
        }
        m_toolPostSetupPoll.stop();
        m_toolPostSetupRunning = false;
        const bool ok = answer.value("exit_code").toInt(-1) == 0;
        if (ok) {
            m_toolSetupNoticeTitle = tr("Setup complete");
            m_toolSetupNoticeText = tr("%1 installed.").arg(m_toolPostSetupKey);
            m_toolSetupNoticeFailed = false;
            const QString bot = m_toolPostSetupBot;
            emit changed();
            if (m_toolOpen && m_bot == bot)
                loadToolSetup();
            load(bot, QStringLiteral("tools"));
        } else {
            toolSetupDone(tr("Setup finished with errors"),
                          tr("Setting up %1 did not finish. Run it again, or check Hermes on your computer.")
                              .arg(m_toolPostSetupKey), true);
        }
    });
}

void CapabilitiesPage::loadToolModels(const QString &provider) {
    if (!m_client || !m_toolOpen || provider.isEmpty() || m_client->status() != GatewayClient::Status::Connected) {
        m_toolModels.clear();
        m_toolModelsProvider.clear();
        m_toolModelsCurrent.clear();
        return;
    }
    const int generation = ++m_toolModelsGeneration;
    m_toolModels.clear();
    m_toolModelsProvider = provider;
    m_toolModelsCurrent.clear();
    emit changed();
    const QString bot = m_bot;
    const QString key = m_toolKey;
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("provider"), provider);
    query.addQueryItem(QStringLiteral("profile"), bot);
    m_client->get(QStringLiteral("/api/tools/toolsets/%1/models").arg(QString::fromLatin1(QUrl::toPercentEncoding(key))),
                  query, [this, generation, bot, key](int status, const QByteArray &body) {
        if (generation != m_toolModelsGeneration || !m_toolOpen || m_toolKey != key || m_bot != bot)
            return;
        if (status != 200)
            return;
        const QJsonObject answer = QJsonDocument::fromJson(body).object();
        if (!answer.value("has_models").toBool()) {
            m_toolModels.clear();
            emit changed();
            return;
        }
        const QString defaultValue = answer.value("default").toString();
        m_toolModelsCurrent = answer.value("current").toString();
        QVariantList rows;
        for (const QJsonValue &value : answer.value("models").toArray()) {
            const QJsonObject row = value.toObject();
            const QString id = row.value("id").toString();
            if (id.isEmpty())
                continue;
            QStringList parts;
            for (const char *field : {"speed", "strengths", "price"}) {
                const QString part = row.value(QLatin1String(field)).toString().trimmed();
                if (!part.isEmpty())
                    parts << part;
            }
            rows << QVariantMap{{"id", id}, {"display", row.value("display").toString(id)},
                                {"caption", parts.join(QStringLiteral(" · "))},
                                {"isDefault", id == defaultValue}, {"isCurrent", id == m_toolModelsCurrent},
                                {"isSelecting", id == m_toolSelectingModel}};
        }
        m_toolModels = rows;
        emit changed();
    });
}

bool CapabilitiesPage::toolModelsActive() const {
    if (m_toolModelsProvider.isEmpty())
        return false;
    return m_toolActiveProvider.compare(m_toolModelsProvider, Qt::CaseInsensitive) == 0;
}

QString CapabilitiesPage::toolModelsFooter() const {
    if (m_toolModels.isEmpty())
        return {};
    return toolModelsActive() ? tr("Applies to %1 only.").arg(botName())
                              : tr("Select this backend first to change its model.");
}

void CapabilitiesPage::selectToolModel(const QString &id) {
    if (!m_client || !m_toolOpen || !toolModelsActive() || !m_toolSelectingModel.isEmpty()
            || m_toolModelsProvider.isEmpty() || m_client->status() != GatewayClient::Status::Connected)
        return;
    QString display = id;
    for (const QVariant &value : std::as_const(m_toolModels)) {
        const QVariantMap row = value.toMap();
        if (row.value("id").toString() == id) {
            display = row.value("display").toString().isEmpty() ? id : row.value("display").toString();
            if (row.value("isCurrent").toBool())
                return;
        }
    }
    const QString bot = m_bot;
    const QString key = m_toolKey;
    const QString provider = m_toolModelsProvider;
    m_toolSelectingModel = id;
    emit changed();
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("profile"), bot);
    m_client->send("PUT", QStringLiteral("/api/tools/toolsets/%1/model").arg(QString::fromLatin1(QUrl::toPercentEncoding(key))),
                   query, QJsonObject{{"model", id}, {"provider", provider}}, [this, id, display, bot, key, provider](int status, const QByteArray &body) {
        if (!m_toolOpen || m_toolKey != key || m_bot != bot)
            return;
        m_toolSelectingModel.clear();
        const QJsonObject answer = QJsonDocument::fromJson(body).object();
        if (status != 200 || answer.value("ok") == QJsonValue(false)) {
            const QString detail = answer.value("detail").toString();
            emit notice(Diagnostics::failed(tr("Couldn’t Select %1: %2")
                                                .arg(display, status == 0 ? tr("Your gateway didn't answer.")
                                                     : !detail.isEmpty() ? detail : tr("the gateway refused it."))));
            emit changed();
            return;
        }
        m_toolModelsCurrent = id;
        QVariantList updated;
        for (const QVariant &value : std::as_const(m_toolModels)) {
            QVariantMap row = value.toMap();
            row.insert("isCurrent", row.value("id").toString() == id);
            row.insert("isSelecting", false);
            updated << row;
        }
        m_toolModels = updated;
        emit changed();
        emit notice(tr("%1 applies to new chats.").arg(display));
        Q_UNUSED(provider)
    });
}

void CapabilitiesPage::loadTerminalBackends() {
    if (!m_client || !m_toolOpen || m_client->status() != GatewayClient::Status::Connected)
        return;
    const int generation = ++m_terminalGeneration;
    m_terminalState = QStringLiteral("loading");
    m_terminalBackends.clear();
    emit changed();
    const QString bot = m_bot;
    const QString key = m_toolKey;
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("profile"), bot);
    m_client->get(QStringLiteral("/api/tools/terminal/backends"), query,
                  [this, generation, bot, key](int status, const QByteArray &body) {
        if (generation != m_terminalGeneration || !m_toolOpen || m_toolKey != key || m_bot != bot)
            return;
        if (status != 200) {
            m_terminalState = QStringLiteral("failed");
            emit changed();
            return;
        }
        const QJsonObject answer = QJsonDocument::fromJson(body).object();
        QVariantList rows;
        for (const QJsonValue &value : answer.value("backends").toArray()) {
            const QJsonObject row = value.toObject();
            const QString name = row.value("name").toString();
            if (name.isEmpty())
                continue;
            rows << QVariantMap{{"name", name}, {"label", row.value("label").toString(name)},
                                {"description", row.value("description").toString()},
                                {"status", row.value("status").toString()},
                                {"statusWords", row.value("status").toString() == u"ready" ? tr("Ready")
                                                 : row.value("status").toString() == u"unavailable" ? tr("Unavailable")
                                                 : tr("Needs setup")},
                                {"detail", row.value("detail").toString()},
                                {"isActive", row.value("active").toBool()},
                                {"isSelecting", name == m_terminalSelecting}};
        }
        m_terminalBackends = rows;
        m_terminalState = QStringLiteral("shown");
        emit changed();
    });
}

void CapabilitiesPage::retryTerminalBackends() {
    if (!m_toolOpen)
        return;
    loadTerminalBackends();
}

bool CapabilitiesPage::terminalBroken() const {
    for (const QVariant &value : m_terminalBackends) {
        const QVariantMap row = value.toMap();
        if (row.value("isActive").toBool() && row.value("status").toString() != u"ready")
            return true;
    }
    return false;
}

void CapabilitiesPage::selectTerminalBackend(const QString &name) {
    if (!m_toolOpen || !m_terminalSelecting.isEmpty())
        return;
    QVariantMap found;
    for (const QVariant &value : m_terminalBackends) {
        const QVariantMap row = value.toMap();
        if (row.value("name").toString() == name)
            found = row;
    }
    if (found.isEmpty() || found.value("isActive").toBool())
        return;
    if (found.value("status").toString() == u"ready") {
        sendTerminalBackend(name, found.value("label").toString().isEmpty() ? name : found.value("label").toString());
        return;
    }
    m_terminalConfirmOpen = true;
    m_terminalConfirmName = name;
    m_terminalConfirmLabel = found.value("label").toString().isEmpty() ? name : found.value("label").toString();
    const QString detail = found.value("detail").toString();
    m_terminalConfirmMessage = detail.isEmpty()
        ? tr("This backend isn’t set up yet. Sessions that start after this change will have no terminal or file tools until setup is finished.")
        : tr("%1 Sessions that start after this change will have no terminal or file tools until setup is finished.").arg(detail);
    emit changed();
}

void CapabilitiesPage::confirmTerminalBackend() {
    if (!m_terminalConfirmOpen)
        return;
    const QString name = m_terminalConfirmName;
    const QString label = m_terminalConfirmLabel;
    m_terminalConfirmOpen = false;
    m_terminalConfirmName.clear();
    m_terminalConfirmLabel.clear();
    m_terminalConfirmMessage.clear();
    sendTerminalBackend(name, label);
}

void CapabilitiesPage::cancelTerminalBackend() {
    if (!m_terminalConfirmOpen)
        return;
    m_terminalConfirmOpen = false;
    m_terminalConfirmName.clear();
    m_terminalConfirmLabel.clear();
    m_terminalConfirmMessage.clear();
    emit changed();
}

void CapabilitiesPage::useLocalTerminal() {
    sendTerminalBackend(QStringLiteral("local"), tr("Local"));
}

void CapabilitiesPage::sendTerminalBackend(const QString &name, const QString &label) {
    if (!m_client || !m_toolOpen || !m_terminalSelecting.isEmpty()
            || m_client->status() != GatewayClient::Status::Connected)
        return;
    const QString bot = m_bot;
    const QString key = m_toolKey;
    m_terminalSelecting = name;
    emit changed();
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("profile"), bot);
    m_client->send("PUT", QStringLiteral("/api/tools/terminal/backend"), query, QJsonObject{{"backend", name}},
                   [this, name, label, bot, key](int status, const QByteArray &body) {
        if (!m_toolOpen || m_toolKey != key || m_bot != bot)
            return;
        m_terminalSelecting.clear();
        const QJsonObject answer = QJsonDocument::fromJson(body).object();
        if (status != 200 || answer.value("ok") == QJsonValue(false)) {
            const QString detail = answer.value("detail").toString();
            emit notice(Diagnostics::failed(tr("Couldn’t Select %1: %2")
                                                .arg(label, status == 0 ? tr("Your gateway didn't answer.")
                                                     : !detail.isEmpty() ? detail : tr("the gateway refused it."))));
            emit changed();
            return;
        }
        emit changed();
        emit notice(name == u"local" ? tr("Terminal commands now run locally. Applies to new sessions.")
                                     : tr("Terminal commands now run via %1. Applies to new chats.").arg(label));
        loadTerminalBackends();
    });
}

// ---- A connector's tool list editor (HQ's spec 3x-capabilities §5.5)

void CapabilitiesPage::resetConnectorTools(const QString &state) {
    ++m_connectorToolsGeneration;
    m_connectorToolsState = state;
    m_connectorToolsSearch.clear();
    m_connectorDiscovered.clear();
    m_connectorToolsHasInclude = false;
    m_connectorSavedInclude.clear();
    m_connectorSavedExclude.clear();
    m_connectorToolSavedEnabled.clear();
    m_connectorToolDraftEnabled.clear();
    m_connectorToolDirtyBaseline.clear();
    m_connectorToolsReadOnly = false;
    m_connectorToolsSaving = false;
    m_connectorToolsDiscardOpen = false;
    m_connectorToolsDiscardPending.clear();
    m_connectorToolsError.clear();
}

void CapabilitiesPage::resetConnectorToolDraft() {
    m_connectorToolDraftEnabled = m_connectorToolSavedEnabled;
    m_connectorToolsError.clear();
}

void CapabilitiesPage::loadConnectorTools() {
    if (!m_connectorOpen || !m_client || m_connectorFromPlugin || !m_connectorOn)
        return;
    if (m_client->status() != GatewayClient::Status::Connected)
        return;
    const int generation = ++m_connectorToolsGeneration;
    const QString bot = m_bot;
    const QString key = m_connectorKey;
    m_connectorToolsState = QStringLiteral("loading");
    m_connectorDiscovered.clear();
    m_connectorToolsHasInclude = false;
    m_connectorSavedInclude.clear();
    m_connectorSavedExclude.clear();
    m_connectorToolSavedEnabled.clear();
    m_connectorToolDraftEnabled.clear();
    m_connectorToolDirtyBaseline.clear();
    m_connectorToolsReadOnly = false;
    m_connectorToolsError.clear();
    m_connectorToolsDiscardOpen = false;
    m_connectorToolsDiscardPending.clear();
    emit changed();
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("profile"), bot);
    m_client->get(QStringLiteral("/api/config"), query, [this, generation, bot, key](int status, const QByteArray &body) {
        if (generation != m_connectorToolsGeneration || !m_connectorOpen || m_connectorKey != key || m_bot != bot)
            return;
        if (status != 200) {
            m_connectorToolsState = QStringLiteral("failed");
            emit changed();
            return;
        }
        const QJsonObject servers = QJsonDocument::fromJson(body).object().value("mcp_servers").toObject();
        if (!servers.contains(key)) {
            m_connectorToolsState = QStringLiteral("failed");
            emit changed();
            return;
        }
        applyConnectorToolsConfig(servers);
        m_client->call(QStringLiteral("mcp.servers.test"), QJsonObject{{"profile", bot}, {"name", key}},
                       [this, generation, bot, key](const QJsonValue &result, const QJsonObject &error) {
            if (generation != m_connectorToolsGeneration || !m_connectorOpen || m_connectorKey != key || m_bot != bot)
                return;
            readConnectorToolsTest(result, error);
        });
    });
}

void CapabilitiesPage::applyConnectorToolsConfig(const QJsonObject &servers) {
    const QJsonObject entry = servers.value(m_connectorKey).toObject();
    m_connectorToolsReadOnly = Capabilities::entryLooksRedacted(entry);
    const Capabilities::ToolFilter filter = Capabilities::toolFilter(entry);
    m_connectorToolsHasInclude = filter.hasInclude;
    m_connectorSavedInclude = filter.include;
    m_connectorSavedExclude = filter.exclude;
}

void CapabilitiesPage::readConnectorToolsTest(const QJsonValue &result, const QJsonObject &error) {
    if (!error.isEmpty()) {
        m_connectorToolsState = QStringLiteral("failed");
        emit changed();
        return;
    }
    const QJsonObject answer = result.toObject();
    if (answer.value("ok") == QJsonValue(false)) {
        if (answer.value("oauth_needed").toBool(false) || connectorState() == u"needs-auth")
            m_connectorToolsState = QStringLiteral("needs-auth");
        else
            m_connectorToolsState = QStringLiteral("failed");
        emit changed();
        return;
    }
    const Capabilities::ToolFilter actual{m_connectorToolsHasInclude, m_connectorSavedInclude, m_connectorSavedExclude};
    m_connectorDiscovered.clear();
    m_connectorToolSavedEnabled.clear();
    m_connectorToolDraftEnabled.clear();
    for (const QJsonValue &value : answer.value("tools").toArray()) {
        const QJsonObject row = value.toObject();
        const QString name = row.value("name").toString();
        if (name.isEmpty())
            continue;
        m_connectorDiscovered.append({name, row.value("description").toString()});
        const bool enabled = Capabilities::toolEnabled(name, actual);
        if (enabled) {
            m_connectorToolSavedEnabled.insert(name);
            m_connectorToolDraftEnabled.insert(name);
        }
    }
    m_connectorToolDirtyBaseline = m_connectorToolSavedEnabled;
    m_connectorToolsState = QStringLiteral("shown");
    emit changed();
}

QVariantList CapabilitiesPage::connectorTools() const {
    QVariantList out;
    if (m_connectorToolsState != u"shown")
        return out;
    const QStringList words = m_connectorToolsSearch.simplified().split(QLatin1Char(' '), Qt::SkipEmptyParts);
    for (const auto &pair : m_connectorDiscovered) {
        const QString haystack = pair.first + QLatin1Char(' ') + pair.second;
        bool matches = true;
        for (const QString &word : words)
            if (!haystack.contains(word, Qt::CaseInsensitive)) {
                matches = false;
                break;
            }
        if (!matches)
            continue;
        out << QVariantMap{{"name", pair.first}, {"description", pair.second},
                           {"enabled", m_connectorToolDraftEnabled.contains(pair.first)}};
    }
    return out;
}

void CapabilitiesPage::setConnectorToolsSearch(const QString &search) {
    if (search == m_connectorToolsSearch)
        return;
    m_connectorToolsSearch = search;
    emit changed();
}

bool CapabilitiesPage::connectorToolsDirty() const {
    return m_connectorToolsState == u"shown" && m_connectorToolDraftEnabled != m_connectorToolSavedEnabled;
}

bool CapabilitiesPage::connectorAllToolsOn() const {
    if (m_connectorDiscovered.isEmpty())
        return false;
    for (const auto &pair : m_connectorDiscovered)
        if (!m_connectorToolDraftEnabled.contains(pair.first))
            return false;
    return true;
}

QString CapabilitiesPage::connectorToolsFooter() const {
    int off = 0;
    int backOn = 0;
    for (const auto &pair : m_connectorDiscovered) {
        const bool drafted = m_connectorToolDraftEnabled.contains(pair.first);
        const bool saved = m_connectorToolSavedEnabled.contains(pair.first);
        if (!drafted)
            ++off;
        if (!saved && drafted)
            ++backOn;
    }
    const QString offText = off == 1 ? tr("1 tool off") : tr("%1 tools off").arg(off);
    const QString backText = backOn == 0 ? tr("none back on") : tr("%1 back on").arg(backOn);
    return offText + QStringLiteral(", ") + backText;
}

void CapabilitiesPage::setConnectorToolEnabled(const QString &name, bool on) {
    if (!m_connectorOpen || m_connectorToolsState != u"shown" || m_connectorToolsReadOnly || m_connectorToolsSaving)
        return;
    if (std::none_of(m_connectorDiscovered.begin(), m_connectorDiscovered.end(), [&](const auto &pair) { return pair.first == name; }))
        return;
    if (on == m_connectorToolDraftEnabled.contains(name))
        return;
    if (on)
        m_connectorToolDraftEnabled.insert(name);
    else
        m_connectorToolDraftEnabled.remove(name);
    emit changed();
}

void CapabilitiesPage::setAllConnectorTools(bool on) {
    if (!m_connectorOpen || m_connectorToolsState != u"shown" || m_connectorToolsReadOnly || m_connectorToolsSaving)
        return;
    for (const auto &pair : m_connectorDiscovered) {
        if (on)
            m_connectorToolDraftEnabled.insert(pair.first);
        else
            m_connectorToolDraftEnabled.remove(pair.first);
    }
    emit changed();
}

void CapabilitiesPage::retryConnectorTools() {
    if (!m_connectorOpen)
        return;
    loadConnectorTools();
}

void CapabilitiesPage::refreshConnectorTools() {
    if (!m_connectorOpen || m_connectorToolsSaving)
        return;
    loadConnectorTools();
}

void CapabilitiesPage::discardConnectorTools() {
    if (!m_connectorOpen || m_connectorToolsState != u"shown" || m_connectorToolsSaving)
        return;
    resetConnectorToolDraft();
    emit changed();
}

void CapabilitiesPage::confirmDiscardConnectorTools() {
    if (!m_connectorToolsDiscardOpen)
        return;
    const QString pending = m_connectorToolsDiscardPending;
    m_connectorToolsDiscardOpen = false;
    m_connectorToolsDiscardPending.clear();
    resetConnectorToolDraft();
    emit changed();
    if (pending == u"close")
        closeConnectorNow();
    else if (pending.startsWith(QLatin1String("tab:")))
        pickTab(pending.mid(4));
    else if (pending.startsWith(QLatin1String("bot:")))
        pickBot(pending.mid(4));
}

void CapabilitiesPage::cancelDiscardConnectorTools() {
    if (!m_connectorToolsDiscardOpen)
        return;
    m_connectorToolsDiscardOpen = false;
    m_connectorToolsDiscardPending.clear();
    emit changed();
}

void CapabilitiesPage::connectorSaveFailed(const QString &detail) {
    m_connectorToolsSaving = false;
    QString reason = tr("Those tool rules were not saved.");
    if (!detail.isEmpty())
        reason += QLatin1Char(' ') + detail;
    m_connectorToolsError = reason;
    emit notice(Diagnostics::failed(tr("Couldn’t Save: %1").arg(reason)));
    emit changed();
}

void CapabilitiesPage::finishConnectorToolSave() {
    m_connectorToolsSaving = false;
    m_connectorToolsError.clear();
    m_connectorRecoveryEntry = {};
    m_connectorToolSavedEnabled = m_connectorToolDraftEnabled;
    m_connectorToolDirtyBaseline = m_connectorToolSavedEnabled;
    emit changed();
    const QString bot = m_bot;
    m_client->call(QStringLiteral("reload.mcp"), QJsonObject{{"confirm", true}});
    load(bot, QStringLiteral("connectors"));
    if (m_connectorOpen && m_connectorOn && !m_connectorFromPlugin)
        loadConnectorTools();
}

void CapabilitiesPage::saveConnectorTools() {
    if (!m_client || !m_connectorOpen || m_connectorToolsSaving || m_connectorToolsReadOnly
            || m_connectorToolsState != u"shown" || !connectorToolsDirty()
            || m_client->status() != GatewayClient::Status::Connected)
        return;
    const QString bot = m_bot;
    const QString key = m_connectorKey;
    const QString name = m_connectorName;
    QStringList discovered;
    QSet<QString> disabled;
    for (const auto &pair : std::as_const(m_connectorDiscovered)) {
        discovered << pair.first;
        if (!m_connectorToolDraftEnabled.contains(pair.first))
            disabled.insert(pair.first);
    }
    m_connectorToolsSaving = true;
    m_connectorToolsError.clear();
    emit changed();
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("profile"), bot);
    m_client->get(QStringLiteral("/api/config"), query,
                  [this, bot, key, name, discovered, disabled](int status, const QByteArray &body) {
        if (!m_connectorOpen || m_connectorKey != key || m_bot != bot)
            return;
        const QJsonObject answer = QJsonDocument::fromJson(body).object();
        if (status != 200) {
            const QString detail = answer.value("detail").toString();
            connectorSaveFailed(status == 0 ? tr("Your gateway didn't answer.") : detail);
            return;
        }
        const QJsonObject servers = answer.value("mcp_servers").toObject();
        if (!servers.contains(key)) {
            m_connectorToolsSaving = false;
            emit notice(tr("This connector is no longer on your gateway."));
            emit changed();
            closeConnectorNow();
            return;
        }
        const QJsonObject oldEntry = servers.value(key).toObject();
        if (Capabilities::entryLooksRedacted(oldEntry)) {
            m_connectorToolsReadOnly = true;
            m_connectorToolsSaving = false;
            m_connectorToolsError = tr("This connector’s tool list can be changed in Hermes on your computer.");
            emit changed();
            return;
        }
        const QJsonObject newEntry = Capabilities::setDisabledTools(oldEntry, disabled, discovered);
        if (newEntry == oldEntry) {
            finishConnectorToolSave();
            return;
        }
        markToolRuleRecovery(bot, key, oldEntry);
        m_client->call(QStringLiteral("mcp.servers.remove"), QJsonObject{{"profile", bot}, {"name", key}},
                       [this, bot, key, name, oldEntry, newEntry](const QJsonValue &result, const QJsonObject &error) {
            if (!m_connectorOpen || m_connectorKey != key || m_bot != bot)
                return;
            if (!error.isEmpty() || result.toObject().value("ok") == QJsonValue(false)) {
                clearToolRuleRecovery(bot, key);
                QString detail = !error.isEmpty() ? error.value("message").toString() : result.toObject().value("detail").toString();
                if (error.value("code").toInt() == 4064)
                    detail = tr("This connector is no longer on your gateway.");
                connectorSaveFailed(detail);
                return;
            }
            m_client->call(QStringLiteral("mcp.servers.add"),
                           QJsonObject{{"profile", bot}, {"name", key}, {"config", newEntry}},
                           [this, bot, key, name, oldEntry](const QJsonValue &added, const QJsonObject &addError) {
                if (!m_connectorOpen || m_connectorKey != key || m_bot != bot)
                    return;
                if (addError.isEmpty() && added.toObject().value("ok") != QJsonValue(false)) {
                    clearToolRuleRecovery(bot, key);
                    finishConnectorToolSave();
                    return;
                }
                QString detail = !addError.isEmpty() ? addError.value("message").toString() : added.toObject().value("detail").toString();
                if (detail.isEmpty())
                    detail = tr("the gateway refused it.");
                // Put the old entry back once; the key in .env was never touched.
                m_client->call(QStringLiteral("mcp.servers.add"),
                               QJsonObject{{"profile", bot}, {"name", key}, {"config", oldEntry}},
                               [this, bot, key, name, detail, oldEntry](const QJsonValue &back, const QJsonObject &backError) {
                    if (!m_connectorOpen || m_connectorKey != key || m_bot != bot)
                        return;
                    if (backError.isEmpty() && back.toObject().value("ok") != QJsonValue(false)) {
                        clearToolRuleRecovery(bot, key);
                        connectorSaveFailed(detail);
                        return;
                    }
                    m_connectorToolsSaving = false;
                    m_connectorRecoveryEntry = oldEntry;
                    m_connectorToolsError = tr("%1 was taken off %2 while saving and could not be put back. Add it again under Connectors.")
                                                .arg(name, botName());
                    emit notice(Diagnostics::failed(tr("Couldn’t Save: %1").arg(m_connectorToolsError)));
                    emit changed();
                });
            });
        });
    });
}


void CapabilitiesPage::setRecoveryStore(SecretStore *secrets, const QString &account) {
    m_secrets = secrets;
    m_recoveryAccount = account;
}

QString CapabilitiesPage::toolRuleRecoveryKey(const QString &bot) const {
    const QString account = m_recoveryAccount.isEmpty() ? QStringLiteral("default") : m_recoveryAccount;
    return QStringLiteral("tool-rules/%1/%2").arg(account, bot);
}

QJsonObject CapabilitiesPage::toolRuleRecoveryServers(const QString &bot) const {
    if (!m_secrets)
        return {};
    const std::optional<QString> raw = m_secrets->lookup(toolRuleRecoveryKey(bot));
    if (!raw || raw->trimmed().isEmpty())
        return {};
    return QJsonDocument::fromJson(raw->toUtf8()).object().value("servers").toObject();
}

void CapabilitiesPage::storeToolRuleRecovery(const QString &bot, const QJsonObject &servers) {
    if (!m_secrets)
        return;
    const QString key = toolRuleRecoveryKey(bot);
    if (servers.isEmpty()) {
        m_secrets->remove(key);
        return;
    }
    m_secrets->store(key, QString::fromUtf8(QJsonDocument(QJsonObject{{"servers", servers}}).toJson(QJsonDocument::Compact)));
}

void CapabilitiesPage::markToolRuleRecovery(const QString &bot, const QString &name, const QJsonObject &entry) {
    if (!m_secrets || entry.isEmpty())
        return;
    QJsonObject servers = toolRuleRecoveryServers(bot);
    servers.insert(name, QJsonObject{{"at", QDateTime::currentMSecsSinceEpoch()}, {"entry", entry}});
    storeToolRuleRecovery(bot, servers);
}

void CapabilitiesPage::clearToolRuleRecovery(const QString &bot, const QString &name) {
    if (!m_secrets)
        return;
    QJsonObject servers = toolRuleRecoveryServers(bot);
    if (!servers.contains(name))
        return;
    servers.remove(name);
    storeToolRuleRecovery(bot, servers);
}

void CapabilitiesPage::checkToolRuleRecovery(const QString &bot, const QJsonArray &servers, std::function<void(bool)> done) {
    if (!m_secrets || !m_client) {
        done(false);
        return;
    }
    const QJsonObject stored = toolRuleRecoveryServers(bot);
    if (stored.isEmpty()) {
        done(false);
        return;
    }
    QSet<QString> present;
    for (const QJsonValue &value : servers) {
        const QString name = value.toObject().value("name").toString();
        if (!name.isEmpty())
            present.insert(name);
    }
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    QJsonObject kept;
    QStringList restore;
    for (auto it = stored.begin(); it != stored.end(); ++it) {
        const QJsonObject marker = it.value().toObject();
        const QJsonObject entry = marker.value("entry").toObject();
        const qint64 at = marker.value("at").toVariant().toLongLong();
        if (entry.isEmpty())
            continue;
        if (present.contains(it.key()))
            continue; // back already: drop the marker
        if (at > 0 && now - at > 30LL * 24 * 60 * 60 * 1000)
            continue; // older than 30 days: the owner probably removed it on purpose
        kept.insert(it.key(), marker);
        restore << it.key();
    }
    if (restore.isEmpty()) {
        storeToolRuleRecovery(bot, {});
        done(false);
        return;
    }
    auto remaining = QSharedPointer<int>::create(restore.size());
    auto restored = QSharedPointer<bool>::create(false);
    auto state = QSharedPointer<QJsonObject>::create(kept);
    for (const QString &name : restore) {
        const QJsonObject entry = kept.value(name).toObject().value("entry").toObject();
        m_client->call(QStringLiteral("mcp.servers.add"),
                       QJsonObject{{"profile", bot}, {"name", name}, {"config", entry}},
                       [this, bot, name, state, remaining, restored, done](const QJsonValue &result, const QJsonObject &error) {
            const bool ok = error.isEmpty() && result.toObject().value("ok") != QJsonValue(false);
            if (ok) {
                state->remove(name);
                *restored = true;
            } else if (error.value("code").toInt() == 4090) {
                state->remove(name); // already there
            }
            if (--(*remaining) > 0)
                return;
            storeToolRuleRecovery(bot, *state);
            if (*restored) {
                m_client->call(QStringLiteral("reload.mcp"), QJsonObject{{"confirm", true}});
                // Only re-read when nothing is left to restore, so a refused add cannot loop forever.
                done(state->isEmpty());
            } else {
                done(false);
            }
        });
    }
}
