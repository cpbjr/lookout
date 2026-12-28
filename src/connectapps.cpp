// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "connectapps.h"
#include "gatewayclient.h"
#include "secretstore.h"
#include "sessions.h"

#include <QDateTime>
#include <QDesktopServices>
#include <QHostAddress>
#include <QJsonDocument>
#include <QJsonValue>
#include <QLocale>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QSharedPointer>
#include <QTcpServer>
#include <QTcpSocket>
#include <QUrlQuery>
#include <algorithm>

namespace ConnectApps {

bool plausibleKey(const QString &key) {
    static const QRegularExpression allowed(QStringLiteral(R"(^[A-Za-z0-9_.\-]{8,256}$)"));
    return allowed.match(key).hasMatch();
}

QString normalizedAlias(const QString &typed) {
    QString out;
    bool dash = false;
    for (const QChar ch : typed.toLower()) {
        const ushort u = ch.unicode();
        if (u < 128 && ch.isLetterOrNumber()) {
            out.append(ch);
            dash = false;
        } else if ((ch == QLatin1Char('-') || ch == QLatin1Char('_') || ch.isSpace()) && !out.isEmpty() && !dash) {
            out.append(QLatin1Char('-'));
            dash = true;
        }
    }
    while (out.endsWith(QLatin1Char('-')))
        out.chop(1);
    if (out.size() > 32)
        out = out.left(32);
    while (out.endsWith(QLatin1Char('-')))
        out.chop(1);
    return out;
}

QString shownAlias(const QString &alias) {
    QStringList parts;
    for (const QString &part : alias.split(QLatin1Char('-'), Qt::SkipEmptyParts)) {
        if (part.isEmpty())
            continue;
        parts << part.left(1).toUpper() + part.mid(1);
    }
    return parts.join(QLatin1Char(' '));
}

bool looksLikeEmail(const QString &text) {
    static const QRegularExpression email(QStringLiteral(R"(^[^\s@]+@[^\s@]+\.[^\s@]+$)"));
    return text.size() <= 254 && email.match(text).hasMatch();
}

QString aliasSuggestion(const QString &email, const QStringList &taken) {
    static const QSet<QString> personal{
        QStringLiteral("gmail.com"), QStringLiteral("googlemail.com"), QStringLiteral("outlook.com"), QStringLiteral("hotmail.com"),
        QStringLiteral("live.com"), QStringLiteral("msn.com"), QStringLiteral("icloud.com"), QStringLiteral("me.com"),
        QStringLiteral("mac.com"), QStringLiteral("yahoo.com"), QStringLiteral("ymail.com"), QStringLiteral("aol.com"),
        QStringLiteral("proton.me"), QStringLiteral("protonmail.com"), QStringLiteral("pm.me"), QStringLiteral("gmx.com"),
        QStringLiteral("gmx.net"), QStringLiteral("fastmail.com"), QStringLiteral("hey.com"), QStringLiteral("zoho.com"),
        QStringLiteral("yandex.com"), QStringLiteral("mail.com")};
    if (!looksLikeEmail(email))
        return {};
    const QString lowered = email.toLower();
    const int at = lowered.indexOf(QLatin1Char('@'));
    if (at <= 0)
        return {};
    const QString local = lowered.left(at);
    const QString domain = lowered.mid(at + 1);
    QString first;
    if (personal.contains(domain)) {
        first = QStringLiteral("personal");
    } else {
        QStringList labels = domain.split(QLatin1Char('.'), Qt::SkipEmptyParts);
        if (labels.size() > 1)
            labels.removeLast();
        if (labels.size() > 1 && QSet<QString>{"co", "com", "org", "net", "ac", "gov", "edu"}.contains(labels.last()))
            labels.removeLast();
        if (!labels.isEmpty())
            first = normalizedAlias(labels.last());
    }
    QString localPart = local;
    if (localPart.contains(QLatin1Char('+')))
        localPart = localPart.left(localPart.indexOf(QLatin1Char('+')));
    localPart.replace(QLatin1Char('.'), QLatin1Char('-'));
    const QString second = normalizedAlias(localPart);
    for (const QString &candidate : {first, second})
        if (!candidate.isEmpty() && !taken.contains(candidate))
            return candidate;
    return {};
}

QString newUserId() {
    QByteArray bytes(6, '\0');
    for (int i = 0; i < bytes.size(); ++i)
        bytes[i] = char(QRandomGenerator::global()->bounded(256));
    return QStringLiteral("dispatch-") + QString::fromLatin1(bytes.toHex());
}

QString sessionIdFromMcpUrl(const QString &url) {
    static const QRegularExpression pattern(QStringLiteral(R"(/tool_router/(?:v\d+/)?([^/?#]+)/mcp)"));
    const auto match = pattern.match(url);
    return match.hasMatch() ? match.captured(1) : QString();
}

bool isMultiAccount(const Session &session, const QSet<QString> &known) {
    if (session.multiAccount.has_value())
        return *session.multiAccount;
    return known.contains(session.id);
}

Session readSession(const QJsonValue &value) {
    Session out;
    const QJsonObject obj = value.toObject();
    auto text = [](const QJsonValue &v) {
        if (v.isString())
            return v.toString().trimmed();
        if (v.isDouble())
            return QString::number(v.toDouble());
        return QString();
    };
    out.id = text(obj.value(QStringLiteral("session_id")));
    if (out.id.isEmpty())
        out.id = text(obj.value(QStringLiteral("id")));
    out.mcpUrl = obj.value(QStringLiteral("mcp")).toObject().value(QStringLiteral("url")).toString();
    out.userId = text(obj.value(QStringLiteral("config")).toObject().value(QStringLiteral("user_id")));
    if (out.userId.isEmpty())
        out.userId = text(obj.value(QStringLiteral("user_id")));
    const QJsonValue configMulti = obj.value(QStringLiteral("config")).toObject().value(QStringLiteral("multi_account"));
    const QJsonValue topMulti = obj.value(QStringLiteral("multi_account"));
    if (configMulti.toObject().value(QStringLiteral("enable")).isBool())
        out.multiAccount = configMulti.toObject().value(QStringLiteral("enable")).toBool();
    else if (topMulti.toObject().value(QStringLiteral("enable")).isBool())
        out.multiAccount = topMulti.toObject().value(QStringLiteral("enable")).toBool();
    return out;
}

Account readAccount(const QJsonValue &value) {
    Account out;
    const QJsonObject obj = value.toObject();
    auto text = [](const QJsonValue &v) {
        if (v.isString())
            return v.toString().trimmed();
        if (v.isDouble())
            return QString::number(v.toDouble());
        return QString();
    };
    out.id = text(obj.value(QStringLiteral("id")));
    if (out.id.isEmpty())
        out.id = text(obj.value(QStringLiteral("nanoid")));
    if (out.id.isEmpty())
        return out;
    out.status = text(obj.value(QStringLiteral("status"))).toUpper();
    out.reason = text(obj.value(QStringLiteral("status_reason")));
    if (out.reason.isEmpty())
        out.reason = text(obj.value(QStringLiteral("statusReason")));
    out.createdAt = text(obj.value(QStringLiteral("created_at")));
    if (out.createdAt.isEmpty())
        out.createdAt = text(obj.value(QStringLiteral("createdAt")));
    out.alias = text(obj.value(QStringLiteral("alias")));
    out.wordId = text(obj.value(QStringLiteral("word_id")));
    return out;
}

Toolkit readToolkit(const QJsonValue &value) {
    Toolkit out;
    const QJsonObject row = value.toObject();
    out.slug = row.value(QStringLiteral("slug")).toString().trimmed();
    if (out.slug.isEmpty())
        return out;
    out.name = row.value(QStringLiteral("name")).toString().trimmed();
    if (out.name.isEmpty())
        out.name = out.slug;
    const QJsonObject meta = row.value(QStringLiteral("meta")).toObject();
    out.logo = meta.value(QStringLiteral("logo")).toString();
    out.description = meta.value(QStringLiteral("description")).toString();
    if (row.value(QStringLiteral("is_no_auth")).isBool())
        out.noAuth = row.value(QStringLiteral("is_no_auth")).toBool();
    else if (meta.value(QStringLiteral("isNoAuth")).isBool())
        out.noAuth = meta.value(QStringLiteral("isNoAuth")).toBool();
    if (row.value(QStringLiteral("connected_account")).isObject()) {
        const Account account = readAccount(row.value(QStringLiteral("connected_account")));
        if (!account.id.isEmpty())
            out.account = account;
    }
    for (const QJsonValue &scheme : row.value(QStringLiteral("composio_managed_auth_schemes")).toArray())
        if (scheme.isString() && !scheme.toString().isEmpty())
            out.managedSchemes << scheme.toString();
    return out;
}

Tool readTool(const QJsonValue &value) {
    Tool out;
    const QJsonObject row = value.toObject();
    out.slug = row.value(QStringLiteral("slug")).toString().trimmed();
    if (out.slug.isEmpty())
        return out;
    out.name = row.value(QStringLiteral("name")).toString().trimmed();
    if (out.name.isEmpty())
        out.name = out.slug;
    out.description = row.value(QStringLiteral("description")).toString();
    return out;
}

Record readRecord(const QJsonValue &value) {
    Record out;
    const QJsonObject obj = value.toObject();
    out.userId = obj.value(QStringLiteral("userId")).toString().trimmed();
    if (out.userId.isEmpty())
        return out;
    out.sessionId = obj.value(QStringLiteral("sessionId")).toString();
    out.allBots = obj.value(QStringLiteral("allBots")).toBool();
    return out;
}

QJsonObject recordJson(const Record &record) {
    return QJsonObject{{QStringLiteral("userId"), record.userId}, {QStringLiteral("sessionId"), record.sessionId},
                       {QStringLiteral("allBots"), record.allBots}};
}

QJsonObject entry(const QString &mcpUrl) {
    return QJsonObject{{QStringLiteral("url"), mcpUrl},
                       {QStringLiteral("headers"), QJsonObject{{QStringLiteral("x-api-key"), QStringLiteral("${COMPOSIO_API_KEY}")}}}};
}

QString maskedMessage(const QJsonValue &body, const QString &key) {
    const QJsonObject obj = body.toObject();
    QString raw = obj.value(QStringLiteral("error")).toObject().value(QStringLiteral("message")).toString().trimmed();
    if (raw.isEmpty())
        raw = obj.value(QStringLiteral("message")).toString().trimmed();
    if (raw.isEmpty())
        return {};
    if (!key.isEmpty())
        raw.replace(key, QStringLiteral("••••••"));
    if (raw.size() > 300)
        raw = raw.left(300);
    return raw;
}

Error errorFor(int status, const QJsonValue &body, const QString &key) {
    const QString own = maskedMessage(body, key);
    if (status == 401)
        return {QStringLiteral("badKey"), QStringLiteral("Composio didn’t accept this API key.")};
    if (status == 403)
        return {QStringLiteral("badKey"), own.isEmpty() ? QStringLiteral("This API key can’t use that Composio project.") : own};
    if (status == 404)
        return {QStringLiteral("notFound"), own.isEmpty() ? QStringLiteral("Composio couldn’t find that.") : own};
    if (status == 429)
        return {QStringLiteral("rateLimited"), QStringLiteral("Composio is rate-limiting requests. Try again in a minute.")};
    if (status == 408 || status >= 500)
        return Error::problem();
    if (status >= 300 && status < 400)
        return Error::problem();
    return {QStringLiteral("rejected"),
            own.isEmpty() ? QStringLiteral("Composio refused the request (%1).").arg(status) : own};
}

QUrl safeConnectLink(const QString &raw, const QUrl &base) {
    const QUrl url(raw);
    if (!url.isValid() || !url.userInfo().isEmpty() || url.host().isEmpty())
        return {};
    const QString host = url.host().toLower();
    if (url.scheme() == QLatin1String("https")
            && (host == QLatin1String("composio.dev") || host.endsWith(QLatin1String(".composio.dev"))))
        return url;
    const bool loopbackBase = base.isValid() && base.scheme() == QLatin1String("http")
            && (base.host() == QLatin1String("127.0.0.1") || base.host() == QLatin1String("localhost")
                || base.host() == QLatin1String("::1"));
    if (loopbackBase && url.scheme() == base.scheme() && url.host().toLower() == base.host().toLower()
            && url.port(80) == base.port(80))
        return url;
    return {};
}

QString nameList(const QStringList &names) {
    if (names.isEmpty())
        return {};
    if (names.size() == 1)
        return names.at(0);
    if (names.size() == 2)
        return names.at(0) + QStringLiteral(" and ") + names.at(1);
    if (names.size() == 3)
        return names.at(0) + QStringLiteral(", ") + names.at(1) + QStringLiteral(" and ") + names.at(2);
    return names.at(0) + QStringLiteral(", ") + names.at(1) + QStringLiteral(" and ") + QString::number(names.size() - 2)
            + QStringLiteral(" more");
}

QString connectedDate(const QString &iso, bool shortForm) {
    if (iso.trimmed().isEmpty())
        return {};
    QDateTime date = QDateTime::fromString(iso, Qt::ISODateWithMs);
    if (!date.isValid())
        date = QDateTime::fromString(iso, Qt::ISODate);
    if (!date.isValid())
        return {};
    return QLocale().toString(date.date(), shortForm ? QStringLiteral("MMM d") : QStringLiteral("MMM d, yyyy"));
}

QStringList popularSlugs() {
    return {QStringLiteral("gmail"), QStringLiteral("googlecalendar"), QStringLiteral("googledrive"), QStringLiteral("slack"),
            QStringLiteral("github"), QStringLiteral("notion"), QStringLiteral("outlook"), QStringLiteral("googlesheets"),
            QStringLiteral("linear"), QStringLiteral("dropbox"), QStringLiteral("hubspot"), QStringLiteral("googledocs"),
            QStringLiteral("jira"), QStringLiteral("asana"), QStringLiteral("trello"), QStringLiteral("zoom")};
}

QStringList heroSlugs() {
    return {QStringLiteral("gmail"), QStringLiteral("googlecalendar"), QStringLiteral("github"), QStringLiteral("slack"),
            QStringLiteral("notion")};
}

QList<Category> categories() {
    return {
        {QStringLiteral("email"), QStringLiteral("Email & Calendar"), QStringLiteral("✉"), QStringLiteral("#D93025"),
         {QStringLiteral("gmail"), QStringLiteral("googlecalendar"), QStringLiteral("outlook"), QStringLiteral("calendly"),
          QStringLiteral("cal"), QStringLiteral("mailchimp"), QStringLiteral("sendgrid")}},
        {QStringLiteral("docs"), QStringLiteral("Docs & Files"), QStringLiteral("▤"), QStringLiteral("#1A5FD0"),
         {QStringLiteral("googledrive"), QStringLiteral("googledocs"), QStringLiteral("googlesheets"), QStringLiteral("notion"),
          QStringLiteral("dropbox"), QStringLiteral("box"), QStringLiteral("one_drive"), QStringLiteral("airtable"),
          QStringLiteral("confluence")}},
        {QStringLiteral("chat"), QStringLiteral("Chat & Meetings"), QStringLiteral("◉"), QStringLiteral("#248A3D"),
         {QStringLiteral("slack"), QStringLiteral("discord"), QStringLiteral("microsoft_teams"), QStringLiteral("zoom"),
          QStringLiteral("telegram"), QStringLiteral("whatsapp")}},
        {QStringLiteral("dev"), QStringLiteral("Developer Tools"), QStringLiteral("⌘"), QStringLiteral("#3A3A3C"),
         {QStringLiteral("github"), QStringLiteral("gitlab"), QStringLiteral("linear"), QStringLiteral("jira"),
          QStringLiteral("sentry"), QStringLiteral("vercel"), QStringLiteral("supabase"), QStringLiteral("bitbucket")}},
        {QStringLiteral("sales"), QStringLiteral("Sales & CRM"), QStringLiteral("▣"), QStringLiteral("#B45309"),
         {QStringLiteral("hubspot"), QStringLiteral("salesforce"), QStringLiteral("pipedrive"), QStringLiteral("attio"),
          QStringLiteral("apollo"), QStringLiteral("zoho")}},
        {QStringLiteral("tasks"), QStringLiteral("Tasks & Projects"), QStringLiteral("✓"), QStringLiteral("#6D28D9"),
         {QStringLiteral("asana"), QStringLiteral("trello"), QStringLiteral("todoist"), QStringLiteral("clickup"),
          QStringLiteral("monday"), QStringLiteral("linear"), QStringLiteral("notion")}}};
}

QStringList tryItPrompts(const QString &slug, const QString &name) {
    static const QHash<QString, QStringList> prompts{
        {QStringLiteral("gmail"), {QStringLiteral("What’s new in my inbox today?"), QStringLiteral("Draft a reply to my latest email")}},
        {QStringLiteral("outlook"), {QStringLiteral("What’s new in my inbox today?"), QStringLiteral("Draft a reply to my latest email")}},
        {QStringLiteral("googlecalendar"), {QStringLiteral("What’s on my calendar tomorrow?"), QStringLiteral("Find a free hour this week")}},
        {QStringLiteral("googledrive"), {QStringLiteral("Find my most recent documents"), QStringLiteral("What’s in my shared folders?")}},
        {QStringLiteral("googledocs"), {QStringLiteral("Summarize my latest document"), QStringLiteral("Start a new doc with meeting notes")}},
        {QStringLiteral("googlesheets"), {QStringLiteral("What’s in my most recent spreadsheet?"), QStringLiteral("Add a row to my latest sheet")}},
        {QStringLiteral("slack"), {QStringLiteral("What did I miss in Slack today?"), QStringLiteral("Draft a message to my team")}},
        {QStringLiteral("github"), {QStringLiteral("What pull requests need my review?"), QStringLiteral("Summarize my open issues")}},
        {QStringLiteral("notion"), {QStringLiteral("Find my most recent Notion pages"), QStringLiteral("Add a to-do to my Notion")}},
        {QStringLiteral("linear"), {QStringLiteral("What issues are assigned to me?"), QStringLiteral("Create an issue for a bug I found")}},
        {QStringLiteral("jira"), {QStringLiteral("What issues are assigned to me?"), QStringLiteral("Summarize this sprint")}},
        {QStringLiteral("hubspot"), {QStringLiteral("Show my newest contacts"), QStringLiteral("Which deals closed this month?")}}};
    return prompts.value(slug, QStringList{QStringLiteral("What can you do with %1?").arg(name)});
}

bool needsOwnApp(const QJsonObject &row) {
    if (row.value(QStringLiteral("no_auth")).toBool() || row.value(QStringLiteral("is_no_auth")).toBool())
        return false;
    const QJsonArray managed = row.value(QStringLiteral("composio_managed_auth_schemes")).toArray();
    for (const QJsonValue &v : managed)
        if (v.isString() && !v.toString().isEmpty())
            return false;
    QStringList schemes;
    for (const QJsonValue &v : row.value(QStringLiteral("auth_schemes")).toArray())
        if (v.isString())
            schemes << v.toString().toUpper();
    if (schemes.isEmpty())
        return false;
    return std::all_of(schemes.begin(), schemes.end(), [](const QString &s) { return s == "OAUTH1" || s == "OAUTH2"; });
}

bool hidden(const Toolkit &toolkit, const QSet<QString> &needsOwnApp, const QSet<QString> &configured) {
    const QString slug = toolkit.slug.toLower();
    if (!needsOwnApp.contains(slug) || configured.contains(slug))
        return false;
    return !toolkit.noAuth && !toolkit.connected() && !toolkit.account.has_value() && toolkit.managedSchemes.isEmpty();
}

bool isOwnAppRefusal(const Error &error) {
    return error.message.toLower().contains(QStringLiteral("does not manage auth"));
}

QString ownAppMessage(const QString &name) {
    return QStringLiteral("Composio doesn’t provide a sign-in for %1. To connect it, add your own %1 developer app as an auth config in your Composio dashboard, then try again.").arg(name);
}

QString dashboardUrl() {
    return QStringLiteral("https://platform.composio.dev");
}

namespace {

struct WhoAmIEntry {
    QString tool;
    QJsonObject arguments;
    QList<QStringList> email;
    QList<QStringList> name;
};

const QHash<QString, WhoAmIEntry> &whoAmITable() {
    static const QHash<QString, WhoAmIEntry> table = [] {
        auto entry = [](const QString &tool, const QJsonObject &args, QList<QStringList> email, QList<QStringList> names = {}) {
            return WhoAmIEntry{tool, args, std::move(email), std::move(names)};
        };
        QHash<QString, WhoAmIEntry> out;
        out.insert(QStringLiteral("googledrive"), entry(QStringLiteral("GOOGLEDRIVE_GET_ABOUT"),
                    QJsonObject{{QStringLiteral("fields"), QStringLiteral("user")}},
                    {{QStringLiteral("user"), QStringLiteral("emailAddress")}},
                    {{QStringLiteral("user"), QStringLiteral("displayName")}}));
        out.insert(QStringLiteral("notion"), entry(QStringLiteral("NOTION_GET_ABOUT_ME"), {},
                    {{QStringLiteral("response_data"), QStringLiteral("bot"), QStringLiteral("owner"), QStringLiteral("user"), QStringLiteral("person"), QStringLiteral("email")}},
                    {{QStringLiteral("response_data"), QStringLiteral("bot"), QStringLiteral("owner"), QStringLiteral("user"), QStringLiteral("name")}}));
        out.insert(QStringLiteral("clickup"), entry(QStringLiteral("CLICKUP_GET_AUTHORIZED_USER"), {},
                    {{QStringLiteral("user"), QStringLiteral("email")}},
                    {{QStringLiteral("user"), QStringLiteral("username")}}));
        out.insert(QStringLiteral("salesforce"), entry(QStringLiteral("SALESFORCE_GET_USER_INFO"), {},
                    {{QStringLiteral("response_data"), QStringLiteral("email")}, {QStringLiteral("response_data"), QStringLiteral("preferred_username")}},
                    {{QStringLiteral("response_data"), QStringLiteral("name")}}));
        out.insert(QStringLiteral("gmail"), entry(QStringLiteral("GMAIL_GET_PROFILE"), QJsonObject{{QStringLiteral("user_id"), QStringLiteral("me")}},
                    {{QStringLiteral("response_data"), QStringLiteral("emailAddress")}, {QStringLiteral("emailAddress")}}));
        out.insert(QStringLiteral("googlecalendar"), entry(QStringLiteral("GOOGLECALENDAR_GET_CALENDAR"), QJsonObject{{QStringLiteral("calendar_id"), QStringLiteral("primary")}},
                    {{QStringLiteral("calendar_data"), QStringLiteral("id")}, {QStringLiteral("calendar_data"), QStringLiteral("summary")}, {QStringLiteral("id")}}));
        out.insert(QStringLiteral("linear"), entry(QStringLiteral("LINEAR_GET_CURRENT_USER"), {},
                    {{QStringLiteral("user"), QStringLiteral("email")}},
                    {{QStringLiteral("user"), QStringLiteral("name")}}));
        out.insert(QStringLiteral("outlook"), entry(QStringLiteral("OUTLOOK_OUTLOOK_GET_PROFILE"), QJsonObject{{QStringLiteral("user_id"), QStringLiteral("me")}},
                    {{QStringLiteral("response_data"), QStringLiteral("mail")}, {QStringLiteral("response_data"), QStringLiteral("userPrincipalName")}},
                    {{QStringLiteral("response_data"), QStringLiteral("displayName")}}));
        out.insert(QStringLiteral("github"), entry(QStringLiteral("GITHUB_GET_THE_AUTHENTICATED_USER"), {},
                    {{QStringLiteral("email")}, {QStringLiteral("response_data"), QStringLiteral("email")}},
                    {{QStringLiteral("name")}, {QStringLiteral("login")}, {QStringLiteral("response_data"), QStringLiteral("name")}, {QStringLiteral("response_data"), QStringLiteral("login")}}));
        return out;
    }();
    return table;
}

QJsonValue atPath(const QJsonValue &root, const QStringList &path) {
    QJsonValue value = root;
    for (const QString &key : path)
        value = value.toObject().value(key);
    return value;
}

QString searchEmail(const QJsonValue &value, int depth) {
    static const QSet<QString> emailKeys{QStringLiteral("emailaddress"), QStringLiteral("email"), QStringLiteral("mail"),
                                          QStringLiteral("userprincipalname"), QStringLiteral("primary_email")};
    if (depth >= 5)
        return {};
    if (value.isObject()) {
        const QJsonObject obj = value.toObject();
        QStringList keys = obj.keys();
        keys.sort();
        for (const QString &key : keys)
            if (emailKeys.contains(key.toLower())) {
                const QString text = obj.value(key).toString().trimmed();
                if (looksLikeEmail(text))
                    return text;
            }
        for (const QString &key : keys) {
            const QString found = searchEmail(obj.value(key), depth + 1);
            if (!found.isEmpty())
                return found;
        }
    } else if (value.isArray()) {
        const QJsonArray items = value.toArray();
        for (int i = 0; i < items.size() && i < 5; ++i) {
            const QString found = searchEmail(items.at(i), depth + 1);
            if (!found.isEmpty())
                return found;
        }
    }
    return {};
}

} // namespace

bool whoAmITable(const QString &slug) {
    return whoAmITable().contains(slug.toLower());
}

Identity readIdentity(const QJsonValue &answer, const QString &slug) {
    Identity out;
    const QJsonObject obj = answer.toObject();
    if (obj.value(QStringLiteral("successful")).isBool() && !obj.value(QStringLiteral("successful")).toBool())
        return out;
    const QJsonValue data = obj.value(QStringLiteral("data"));
    if (!data.isObject())
        return out;
    const auto &table = whoAmITable();
    const auto it = table.find(slug.toLower());
    if (it == table.end())
        return out;
    QString email;
    for (const QStringList &path : it->email) {
        const QString text = atPath(data, path).toString().trimmed();
        if (looksLikeEmail(text)) {
            email = text;
            break;
        }
    }
    if (email.isEmpty())
        email = searchEmail(data, 0);
    QString name;
    for (const QStringList &path : it->name) {
        const QString text = atPath(data, path).toString().trimmed();
        if (!text.isEmpty() && text.size() <= 120) {
            name = text;
            break;
        }
    }
    if (email.isEmpty() && name.isEmpty())
        return out;
    if (name == email)
        name.clear();
    out.email = email;
    out.name = name;
    return out;
}

QString accountTitle(const Account &account, int number, const Identity &identity) {
    if (!account.alias.isEmpty())
        return shownAlias(account.alias);
    if (!identity.email.isEmpty())
        return identity.email;
    return QStringLiteral("Account %1").arg(number);
}

QString accountEmailLine(const Account &account, const Identity &identity) {
    if (!account.alias.isEmpty() && !identity.email.isEmpty())
        return identity.email;
    return {};
}

} // namespace ConnectApps

// ---- The only requests Connect Apps can make to Composio (HQ's spec 3x-capabilities §10.2).

class ComposioClient : public QObject {
public:
    using Done = std::function<void(const ConnectApps::Error &error, const QJsonValue &body)>;

    explicit ComposioClient(SecretStore *secrets, QObject *parent = nullptr)
        : QObject(parent), m_secrets(secrets) {
        m_network = new QNetworkAccessManager(this);
    }
    void setBase(const QUrl &base) { m_base = base; }
    QUrl base() const { return m_base; }

    void createSession(const QString &userId, Done done, const QString &keyOverride = {}) {
        const QJsonObject body{{QStringLiteral("user_id"), userId},
                               {QStringLiteral("manage_connections"), QJsonObject{{QStringLiteral("enable"), true}}},
                               {QStringLiteral("multi_account"), multiAccountConfig()}};
        send(QStringLiteral("POST"), QStringLiteral("/api/v3.1/tool_router/session"), {}, body, keyOverride, done);
    }
    void readSession(const QString &id, Done done, const QString &keyOverride = {}) {
        send(QStringLiteral("GET"), QStringLiteral("/api/v3.1/tool_router/session/") + segment(id), {}, {}, keyOverride, done);
    }
    void checkKey(const QString &key, const QString &userId, const QString &knownSession, Done done) {
        if (!knownSession.isEmpty()) {
            readSession(knownSession, [this, key, userId, done](const ConnectApps::Error &error, const QJsonValue &body) {
                if (error.kind != QLatin1String("notFound")) {
                    done(error, body);
                    return;
                }
                createSession(userId, done, key);
            }, key);
            return;
        }
        createSession(userId, done, key);
    }
    void toolkits(const QString &session, const QString &search, const QStringList &slugs, const QString &cursor,
                  int limit, bool connectedOnly, Done done) {
        QList<QPair<QString, QString>> query;
        query.append({QStringLiteral("limit"), QString::number(limit)});
        if (!search.isEmpty())
            query.append({QStringLiteral("search"), search});
        if (!slugs.isEmpty())
            query.append({QStringLiteral("toolkits"), slugs.join(QLatin1Char(','))});
        if (!cursor.isEmpty())
            query.append({QStringLiteral("cursor"), cursor});
        if (connectedOnly)
            query.append({QStringLiteral("is_connected"), QStringLiteral("true")});
        send(QStringLiteral("GET"), QStringLiteral("/api/v3.1/tool_router/session/") + segment(session) + QStringLiteral("/toolkits"),
             query, {}, {}, done);
    }
    void link(const QString &session, const QString &toolkit, const QString &alias, const QString &callback, Done done) {
        QJsonObject body{{QStringLiteral("toolkit"), toolkit}};
        if (!alias.isEmpty())
            body.insert(QStringLiteral("alias"), alias);
        if (!callback.isEmpty())
            body.insert(QStringLiteral("callback_url"), callback);
        const QString path = alias.isEmpty()
                ? QStringLiteral("/api/v3/tool_router/session/") + segment(session) + QStringLiteral("/link")
                : QStringLiteral("/api/v3.1/tool_router/session/") + segment(session) + QStringLiteral("/link");
        send(QStringLiteral("POST"), path, {}, body, {}, done);
    }
    void account(const QString &id, Done done) {
        send(QStringLiteral("GET"), QStringLiteral("/api/v3/connected_accounts/") + segment(id), {}, {}, {}, done);
    }
    void disconnect(const QString &id, Done done) {
        send(QStringLiteral("DELETE"), QStringLiteral("/api/v3/connected_accounts/") + segment(id), {}, {}, {}, done);
    }
    void accounts(const QString &user, const QString &toolkit, Done done) {
        QList<QPair<QString, QString>> query{
            {QStringLiteral("user_ids"), user}, {QStringLiteral("toolkit_slugs"), toolkit},
            {QStringLiteral("order_by"), QStringLiteral("created_at")}, {QStringLiteral("order_direction"), QStringLiteral("asc")},
            {QStringLiteral("limit"), QStringLiteral("50")}};
        send(QStringLiteral("GET"), QStringLiteral("/api/v3.1/connected_accounts"), query, {}, {}, done);
    }
    void rename(const QString &id, const QString &alias, Done done) {
        send(QStringLiteral("PATCH"), QStringLiteral("/api/v3.1/connected_accounts/") + segment(id), {},
             QJsonObject{{QStringLiteral("alias"), alias}}, {}, done);
    }
    void tools(const QString &toolkit, bool important, Done done) {
        QList<QPair<QString, QString>> query{{QStringLiteral("toolkit_slug"), toolkit}, {QStringLiteral("limit"), QStringLiteral("50")}};
        if (important)
            query.append({QStringLiteral("important"), QStringLiteral("true")});
        send(QStringLiteral("GET"), QStringLiteral("/api/v3/tools"), query, {}, {}, done);
    }
    void toolsBoth(const QString &toolkit, Done done) {
        tools(toolkit, true, [this, toolkit, done](const ConnectApps::Error &error, const QJsonValue &body) {
            if (!error.isEmpty()) {
                done(error, body);
                return;
            }
            if (!body.toObject().value(QStringLiteral("items")).toArray().isEmpty()) {
                done(error, body);
                return;
            }
            tools(toolkit, false, done);
        });
    }
    void whoAmI(const QString &slug, const QString &account, const QString &user, Done done) {
        QString tool;
        QJsonObject args;
        const QString key = slug.toLower();
        if (key == QLatin1String("googledrive")) {
            tool = QStringLiteral("GOOGLEDRIVE_GET_ABOUT");
            args = QJsonObject{{QStringLiteral("fields"), QStringLiteral("user")}};
        } else if (key == QLatin1String("notion")) {
            tool = QStringLiteral("NOTION_GET_ABOUT_ME");
        } else if (key == QLatin1String("clickup")) {
            tool = QStringLiteral("CLICKUP_GET_AUTHORIZED_USER");
        } else if (key == QLatin1String("salesforce")) {
            tool = QStringLiteral("SALESFORCE_GET_USER_INFO");
        } else if (key == QLatin1String("gmail")) {
            tool = QStringLiteral("GMAIL_GET_PROFILE");
            args = QJsonObject{{QStringLiteral("user_id"), QStringLiteral("me")}};
        } else if (key == QLatin1String("googlecalendar")) {
            tool = QStringLiteral("GOOGLECALENDAR_GET_CALENDAR");
            args = QJsonObject{{QStringLiteral("calendar_id"), QStringLiteral("primary")}};
        } else if (key == QLatin1String("linear")) {
            tool = QStringLiteral("LINEAR_GET_CURRENT_USER");
        } else if (key == QLatin1String("outlook")) {
            tool = QStringLiteral("OUTLOOK_OUTLOOK_GET_PROFILE");
            args = QJsonObject{{QStringLiteral("user_id"), QStringLiteral("me")}};
        } else if (key == QLatin1String("github")) {
            tool = QStringLiteral("GITHUB_GET_THE_AUTHENTICATED_USER");
        } else {
            done({}, QJsonValue());
            return;
        }
        const QJsonObject body{{QStringLiteral("connected_account_id"), account}, {QStringLiteral("user_id"), user},
                               {QStringLiteral("arguments"), args}};
        send(QStringLiteral("POST"), QStringLiteral("/api/v3/tools/execute/") + segment(tool), {}, body, {}, done);
    }
    void appsNeedingOwnSignIn(Done done) {
        struct Chain {
            QSet<QString> slugs;
            QString cursor;
            int pages = 0;
        };
        auto chain = QSharedPointer<Chain>::create();
        auto self = QSharedPointer<std::function<void()>>::create();
        *self = [this, chain, done, self]() {
            if (chain->pages >= 5) {
                done({}, QJsonValue::fromVariant(chain->slugs.values()));
                return;
            }
            chain->pages++;
            QList<QPair<QString, QString>> query{{QStringLiteral("limit"), QStringLiteral("1000")}};
            if (!chain->cursor.isEmpty())
                query.append({QStringLiteral("cursor"), chain->cursor});
            send(QStringLiteral("GET"), QStringLiteral("/api/v3/toolkits"), query, {}, {},
                 [this, chain, done, self](const ConnectApps::Error &error, const QJsonValue &body) {
                if (!error.isEmpty()) {
                    done(error, {});
                    return;
                }
                const QJsonObject obj = body.toObject();
                for (const QJsonValue &row : obj.value(QStringLiteral("items")).toArray()) {
                    const QJsonObject item = row.toObject();
                    if (ConnectApps::needsOwnApp(item)) {
                        const QString slug = item.value(QStringLiteral("slug")).toString().trimmed().toLower();
                        if (!slug.isEmpty())
                            chain->slugs.insert(slug);
                    }
                }
                const QJsonValue next = obj.value(QStringLiteral("next_cursor"));
                chain->cursor = next.isDouble() ? QString::number(next.toDouble()) : next.toString().trimmed();
                if (chain->cursor.isEmpty())
                    done({}, QJsonValue::fromVariant(chain->slugs.values()));
                else
                    (*self)();
            });
        };
        (*self)();
    }
    void appsWithOwnAuthConfig(Done done) {
        send(QStringLiteral("GET"), QStringLiteral("/api/v3/auth_configs"), {{QStringLiteral("limit"), QStringLiteral("200")}}, {}, {}, done);
    }

    static QJsonObject multiAccountConfig() {
        return QJsonObject{{QStringLiteral("enable"), true}, {QStringLiteral("max_accounts_per_toolkit"), 5},
                           {QStringLiteral("require_explicit_selection"), false}};
    }

private:
    static QString segment(const QString &value) {
        if (value == QLatin1String(".") || value == QLatin1String(".."))
            return QStringLiteral("_");
        return QString::fromLatin1(QUrl::toPercentEncoding(value));
    }
    void send(const QString &method, const QString &path, const QList<QPair<QString, QString>> &query,
              const QJsonObject &body, const QString &keyOverride, Done done) {
        const QString stored = !keyOverride.isEmpty() ? keyOverride
                : (m_secrets ? m_secrets->lookup(ConnectApps::KeyName).value_or(QString()) : QString());
        if (stored.isEmpty()) {
            done({QStringLiteral("noKey"), QStringLiteral("Add your Composio API key first.")}, {});
            return;
        }
        QUrl url(m_base.toString(QUrl::StripTrailingSlash) + path);
        if (!query.isEmpty()) {
            QUrlQuery q;
            for (const auto &pair : query)
                q.addQueryItem(pair.first, pair.second);
            url.setQuery(q);
        }
        if (!url.isValid() || url.host().isEmpty() || url.scheme() != m_base.scheme() || url.host() != m_base.host()) {
            done(ConnectApps::Error::problem(), {});
            return;
        }
        QNetworkRequest request(url);
        request.setRawHeader("x-api-key", stored.toUtf8());
        request.setRawHeader("Accept", "application/json");
        request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
        QByteArray payload;
        if (!body.isEmpty() || method == QLatin1String("POST") || method == QLatin1String("PATCH")) {
            payload = QJsonDocument(body).toJson(QJsonDocument::Compact);
            request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
        }
        struct ReplyState {
            bool done = false;
            bool timedOut = false;
        };
        auto state = QSharedPointer<ReplyState>::create();
        QNetworkReply *reply = nullptr;
        if (method == QLatin1String("GET"))
            reply = m_network->get(request);
        else if (method == QLatin1String("POST"))
            reply = m_network->post(request, payload);
        else
            reply = m_network->sendCustomRequest(request, method.toUtf8(), payload);
        auto *timer = new QTimer(reply);
        timer->setSingleShot(true);
        connect(timer, &QTimer::timeout, reply, [reply, state] {
            if (state->done)
                return;
            state->timedOut = true;
            reply->abort();
        });
        timer->start(20000);
        connect(reply, &QNetworkReply::finished, this, [reply, state, stored, done] {
            if (state->done)
                return;
            state->done = true;
            const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            const QByteArray bytes = reply->readAll();
            const QNetworkReply::NetworkError networkError = reply->error();
            reply->deleteLater();
            if (status >= 300 && status < 400) {
                done(ConnectApps::Error::problem(), {});
                return;
            }
            if (status >= 100) {
                if (bytes.size() > 2 * 1024 * 1024) {
                    done(ConnectApps::Error::problem(), {});
                    return;
                }
                const QJsonDocument doc = QJsonDocument::fromJson(bytes);
                const QJsonValue value = doc.isObject() ? QJsonValue(doc.object()) : QJsonValue();
                if (status >= 200 && status < 300) {
                    done({}, value);
                    return;
                }
                done(ConnectApps::errorFor(status, value, stored), value);
                return;
            }
            if (networkError == QNetworkReply::OperationCanceledError && state->timedOut) {
                done({QStringLiteral("network"), QStringLiteral("Composio took too long to answer")}, {});
                return;
            }
            if (networkError == QNetworkReply::TimeoutError) {
                done({QStringLiteral("network"), QStringLiteral("Composio took too long to answer")}, {});
                return;
            }
            done({QStringLiteral("network"), QStringLiteral("Couldn’t reach Composio")}, {});
        });
    }

    SecretStore *m_secrets = nullptr;
    QNetworkAccessManager *m_network = nullptr;
    QUrl m_base{QStringLiteral("https://backend.composio.dev")};
};

namespace {

template <typename T>
void runBatched(const QList<T> &items, int width,
                std::function<void(const T &, std::function<void()>)> work, std::function<void()> done) {
    struct State {
        int next = 0;
        int active = 0;
        int finished = 0;
        int total = 0;
    };
    auto st = QSharedPointer<State>::create();
    st->total = int(items.size());
    if (st->total == 0) {
        done();
        return;
    }
    auto pump = QSharedPointer<std::function<void()>>::create();
    *pump = [items, width, work, done, st, pump]() {
        while (st->active < width && st->next < st->total) {
            const T item = items.at(st->next++);
            ++st->active;
            auto once = QSharedPointer<bool>::create(false);
            work(item, [st, pump, done, once]() {
                if (*once)
                    return;
                *once = true;
                --st->active;
                ++st->finished;
                if (st->finished >= st->total) {
                    done();
                    return;
                }
                (*pump)();
            });
        }
    };
    (*pump)();
}

QString restDetail(int status, const QByteArray &body, const QString &fallback) {
    Q_UNUSED(status);
    const QJsonObject answer = QJsonDocument::fromJson(body).object();
    QString detail = answer.value(QStringLiteral("detail")).toString().trimmed();
    if (detail.isEmpty())
        detail = answer.value(QStringLiteral("message")).toString().trimmed();
    if (!detail.isEmpty())
        return detail;
    return fallback;
}

} // namespace

ConnectAppsPage::ConnectAppsPage(GatewayClient *client, BotModel *bots, QObject *parent)
    : QObject(parent), m_client(client), m_bots(bots) {
    const QUrl overrideBase(qEnvironmentVariable("LOOKOUT_COMPOSIO_BASE"));
    if (overrideBase.isValid() && overrideBase.scheme() == QLatin1String("http") && overrideBase.port() > 0
            && (overrideBase.host() == QLatin1String("127.0.0.1") || overrideBase.host() == QLatin1String("localhost")
                || overrideBase.host() == QLatin1String("::1")))
        m_base = overrideBase;
    m_composio = new ComposioClient(nullptr, this);
    m_composio->setBase(m_base);
    m_searchTimer.setSingleShot(true);
    connect(&m_searchTimer, &QTimer::timeout, this, &ConnectAppsPage::runSearch);
    m_allSearchTimer.setSingleShot(true);
    connect(&m_allSearchTimer, &QTimer::timeout, this, [this] { loadAllPage(true); });
    m_connectPoll.setInterval(m_pollMs);
    connect(&m_connectPoll, &QTimer::timeout, this, &ConnectAppsPage::pollConnectAccount);
    m_connectTimer.setSingleShot(true);
    connect(&m_connectTimer, &QTimer::timeout, this, [this] {
        if (m_connectPhase != QLatin1String("sign-in") && m_connectPhase != QLatin1String("checking"))
            return;
        if (!m_run.callbackSeen) {
            m_connectOutcomeKind = QStringLiteral("unfinished");
            m_connectOutcome.clear();
            finishConnectRun();
        } else {
            connectRunFailed(tr("Composio is still finishing this sign-in. Check again in a moment."));
        }
    });
    m_reconcileTimer.setSingleShot(true);
    connect(&m_reconcileTimer, &QTimer::timeout, this, &ConnectAppsPage::reconcile);
    m_reconcilePoll.setInterval(m_reconcilePollMs);
    connect(&m_reconcilePoll, &QTimer::timeout, this, &ConnectAppsPage::rosterRefreshRequested);
    m_callbackServer = new QTcpServer(this);
    connect(m_callbackServer, &QTcpServer::newConnection, this, &ConnectAppsPage::onAuthConnection);
    if (m_client) {
        connect(m_client, &GatewayClient::statusChanged, this, [this](GatewayClient::Status status) {
            if (status == GatewayClient::Status::Connected) {
                scheduleReconcile();
                updateReconcilePoll();
            } else {
                m_reconcilePoll.stop();
            }
        });
    }
    if (m_bots) {
        connect(m_bots, &BotModel::countChanged, this, [this] {
            if (m_phase == QLatin1String("ready"))
                loadBots();
            scheduleReconcile();
        });
    }
}

void ConnectAppsPage::emitChanged() {
    emit changed();
}

void ConnectAppsPage::setSecrets(SecretStore *secrets) {
    m_secrets = secrets;
    if (m_composio)
        m_composio->deleteLater();
    m_composio = new ComposioClient(m_secrets, this);
    m_composio->setBase(m_base);
}

void ConnectAppsPage::setScope(const QString &account) {
    if (account == m_scope)
        return;
    m_scope = account;
    resetTransient();
    m_phase.clear();
    m_view = QStringLiteral("home");
    m_keySaved = false;
    m_keyHint.clear();
    m_gatewayKeyProfile.clear();
    m_record = {};
    m_recordLoaded = false;
    m_session = {};
    loadSavedCache();
    m_identitiesRead = false;
    m_identities.clear();
    m_identityAsked.clear();
    emit changed();
}

void ConnectAppsPage::setSaved(const QJsonObject &saved) {
    m_saved = saved;
    loadSavedCache();
    m_identitiesRead = false;
    m_identities.clear();
    readIdentities();
    emit changed();
}

void ConnectAppsPage::setBaseUrl(const QUrl &base) {
    m_base = base;
    if (m_composio)
        m_composio->setBase(base);
}

QString ConnectAppsPage::pageTitle() const {
    if (m_view == QLatin1String("bots"))
        return tr("Bots");
    if (m_view == QLatin1String("category"))
        return m_categoryTitle;
    if (m_view == QLatin1String("all"))
        return tr("All Apps");
    if (m_view == QLatin1String("actions"))
        return m_appToolkit.slug.isEmpty() ? tr("Actions") : tr("%1 Actions").arg(m_appToolkit.name);
    if (m_view == QLatin1String("account"))
        return tr("Account");
    if (m_view == QLatin1String("app"))
        return m_appToolkit.name;
    return tr("Connect Apps");
}

void ConnectAppsPage::resetTransient() {
    m_searchTimer.stop();
    m_allSearchTimer.stop();
    m_connectPoll.stop();
    m_connectTimer.stop();
    closeCallbackServer();
    m_connectPhase.clear();
    m_connectOutcomeKind.clear();
    m_connectOutcome.clear();
    m_connectAdding = false;
    m_connected.clear();
    m_connectedLoaded = false;
    m_connectedError.clear();
    m_popular.clear();
    m_popularLoaded = false;
    m_results.clear();
    m_resultsLoaded = false;
    m_searchError.clear();
    m_needsOwnApp.clear();
    m_ownAuthConfigs.clear();
    m_signInRulesLoaded = false;
    m_signInRulesAt = 0;
    m_categoryAppsAll.clear();
    m_categoryId.clear();
    m_categoryTitle.clear();
    m_categoryLoaded = false;
    m_categoryLoading = false;
    m_categoryError.clear();
    m_categoryFilter.clear();
    m_allApps.clear();
    m_allAppsNext.clear();
    m_allAppsLoaded = false;
    m_allAppsLoadingMore = false;
    m_allAppsError.clear();
    m_allQuery.clear();
    m_botStates.clear();
    m_botsLoaded = false;
    m_applyingAll = false;
    m_botsNoticeTitle.clear();
    m_botsNoticeText.clear();
    m_botsNoticeError = false;
    m_botBusy.clear();
    m_appOpen = false;
    m_appError.clear();
    m_appAccounts.clear();
    m_appTools.clear();
    m_appToolsLoaded = false;
    m_actionFilter.clear();
    m_accountId.clear();
    m_accountNotice.clear();
    m_disconnecting = false;
    m_accountBusy = false;
    m_busyAccountId.clear();
    m_removing = false;
    m_removingLabel.clear();
    m_settingUp = false;
    m_gatewayKeyProfile.clear();
    m_findingGatewayKey = false;
    m_setupNoticeTitle.clear();
    m_setupNoticeText.clear();
    m_setupNoticeError = false;
    m_moving = false;
    m_reconciling = false;
    m_reconcileTimer.stop();
    m_reconcilePoll.stop();
    m_reconcileTry = 0;
}

void ConnectAppsPage::leave() {
    cancelConnect();
    m_connectAdding = false;
    m_view = QStringLiteral("home");
    m_appOrigin = QStringLiteral("home");
    m_actionFilter.clear();
    m_accountId.clear();
    m_accountNotice.clear();
    emit changed();
}

void ConnectAppsPage::back() {
    if (m_view == QLatin1String("account")) {
        m_view = QStringLiteral("app");
        m_accountId.clear();
        m_accountNotice.clear();
        m_disconnecting = false;
        emit changed();
        return;
    }
    if (m_view == QLatin1String("actions")) {
        m_view = QStringLiteral("app");
        m_actionFilter.clear();
        emit changed();
        return;
    }
    if (m_view == QLatin1String("app")) {
        if (!m_connectPhase.isEmpty() && m_connectPhase != QLatin1String("idle"))
            cancelConnect();
        m_connectOutcomeKind.clear();
        m_connectOutcome.clear();
        m_view = m_appOrigin.isEmpty() ? QStringLiteral("home") : m_appOrigin;
        emit changed();
        return;
    }
    m_view = QStringLiteral("home");
    emit changed();
}

void ConnectAppsPage::refreshKeyStatus() {
    const bool was = m_keySaved;
    const QString oldHint = m_keyHint;
    QString key;
    if (m_secrets) {
        const std::optional<QString> stored = m_secrets->lookup(ConnectApps::KeyName);
        if (stored)
            key = *stored;
    }
    m_keySaved = !key.isEmpty();
    m_keyHint = m_keySaved ? key.right(4) : QString();
    if (was != m_keySaved || oldHint != m_keyHint)
        emit changed();
}

void ConnectAppsPage::loadSavedCache() {
    const QJsonObject sessions = savedSection(QStringLiteral("sessions")).toObject();
    const QJsonObject row = sessions.value(scopeKey()).toObject();
    m_cachedUserId = row.value(QStringLiteral("userId")).toString();
    m_cachedSessionId = row.value(QStringLiteral("sessionId")).toString();
}

QString ConnectAppsPage::scopeKey() const {
    return m_scope.isEmpty() ? QStringLiteral("default") : m_scope;
}

void ConnectAppsPage::saveSection(const QString &section, const QJsonValue &value) {
    if (value.isUndefined()) {
        if (m_saved.contains(section)) {
            m_saved.remove(section);
            emit settingsChanged();
        }
        return;
    }
    if (m_saved.value(section) == value)
        return;
    m_saved.insert(section, value);
    emit settingsChanged();
}

QJsonValue ConnectAppsPage::savedSection(const QString &section) const {
    return m_saved.value(section);
}

void ConnectAppsPage::saveScoped(const QString &section, const QJsonValue &value) {
    QJsonObject all = m_saved.value(section).toObject();
    if (value.isNull() || value.isUndefined())
        all.remove(scopeKey());
    else
        all.insert(scopeKey(), value);
    saveSection(section, all.isEmpty() ? QJsonValue(QJsonValue::Undefined) : QJsonValue(all));
}

void ConnectAppsPage::cacheSession(const QString &userId, const QString &sessionId) {
    m_cachedUserId = userId;
    m_cachedSessionId = sessionId;
    saveScoped(QStringLiteral("sessions"), QJsonObject{{QStringLiteral("userId"), userId},
                                                       {QStringLiteral("sessionId"), sessionId}});
}

QString ConnectAppsPage::cachedUserId() const {
    return m_cachedUserId;
}

QString ConnectAppsPage::cachedSessionId() const {
    return m_cachedSessionId;
}

QSet<QString> ConnectAppsPage::knownMultiAccount() const {
    QSet<QString> out;
    const QJsonObject all = m_saved.value(QStringLiteral("multi")).toObject();
    for (const QJsonValue &v : all.value(scopeKey()).toArray())
        if (v.isString() && !v.toString().isEmpty())
            out.insert(v.toString());
    return out;
}

void ConnectAppsPage::noteMultiAccount(const ConnectApps::Session &session) {
    if (session.multiAccount.has_value() && !*session.multiAccount)
        return;
    QSet<QString> known = knownMultiAccount();
    if (known.contains(session.id))
        return;
    known.insert(session.id);
    QStringList sorted = known.values();
    sorted.sort();
    while (sorted.size() > 8)
        sorted.removeFirst();
    saveScoped(QStringLiteral("multi"), QJsonArray::fromStringList(sorted));
}

bool ConnectAppsPage::verified(const QString &profile) const {
    const QJsonObject all = m_saved.value(QStringLiteral("verified")).toObject();
    for (const QJsonValue &v : all.value(scopeKey()).toArray())
        if (v.toString() == profile)
            return true;
    return false;
}

void ConnectAppsPage::writeVerified(const QSet<QString> &ids) {
    QStringList sorted = ids.values();
    sorted.sort();
    saveScoped(QStringLiteral("verified"), QJsonArray::fromStringList(sorted));
}

void ConnectAppsPage::markVerified(const QString &profile) {
    QSet<QString> ids;
    const QJsonObject all = m_saved.value(QStringLiteral("verified")).toObject();
    for (const QJsonValue &v : all.value(scopeKey()).toArray())
        ids.insert(v.toString());
    if (ids.contains(profile))
        return;
    ids.insert(profile);
    writeVerified(ids);
}

void ConnectAppsPage::clearVerified() {
    saveScoped(QStringLiteral("verified"), QJsonValue::Null);
}

void ConnectAppsPage::readIdentities() {
    if (m_identitiesRead)
        return;
    m_identitiesRead = true;
    const QJsonObject all = m_saved.value(QStringLiteral("identities")).toObject();
    const QJsonObject saved = all.value(scopeKey()).toObject();
    for (auto it = saved.begin(); it != saved.end(); ++it) {
        const QJsonObject row = it.value().toObject();
        const ConnectApps::Identity id{row.value(QStringLiteral("email")).toString(), row.value(QStringLiteral("name")).toString()};
        if (!m_identities.contains(it.key()) && (!id.email.isEmpty() || !id.name.isEmpty()))
            m_identities.insert(it.key(), id);
    }
}

void ConnectAppsPage::saveIdentities() {
    QJsonObject rows;
    for (auto it = m_identities.cbegin(); it != m_identities.cend(); ++it)
        rows.insert(it.key(), QJsonObject{{QStringLiteral("email"), it.value().email}, {QStringLiteral("name"), it.value().name}});
    saveScoped(QStringLiteral("identities"), rows);
}


void ConnectAppsPage::updateReconcilePoll() {
    const bool active = reconcileActive();
    if (active && !m_reconcilePoll.isActive())
        m_reconcilePoll.start();
    else if (!active)
        m_reconcilePoll.stop();
}

bool ConnectAppsPage::reconcileActive() const {
    if (!m_client || m_client->status() != GatewayClient::Status::Connected)
        return false;
    if (!m_secrets || !m_secrets->lookup(ConnectApps::KeyName).has_value())
        return false;
    return m_record.allBots && !m_moving && m_reconcileTry < 6;
}

void ConnectAppsPage::scheduleReconcile() {
    if (!m_client || m_client->status() != GatewayClient::Status::Connected)
        return;
    if (!m_secrets || !m_secrets->lookup(ConnectApps::KeyName).has_value())
        return;
    if (m_applyingAll || m_moving || m_reconciling || m_reconcileTry >= 6)
        return;
    if (!m_reconcileTimer.isActive())
        m_reconcileTimer.start(qMax(0, m_reconcileDebounceMs));
}

void ConnectAppsPage::evaluateReconcile() {
    scheduleReconcile();
}

void ConnectAppsPage::start() {
    if (m_phase == QLatin1String("loading"))
        return;
    refreshKeyStatus();
    if (m_phase == QLatin1String("ready")) {
        refreshHome();
        updateReconcilePoll();
        return;
    }
    if (!m_keySaved) {
        m_phase = QStringLiteral("setup");
        m_error.clear();
        emit changed();
        findGatewayKey();
        return;
    }
    m_phase = QStringLiteral("loading");
    m_error.clear();
    const int gen = ++m_generation;
    emit changed();
    fetchRecord([this, gen](bool, const ConnectApps::Record &record) {
        if (gen != m_generation)
            return;
        m_record = record;
        m_recordLoaded = true;
        const QString user = record.valid() ? record.userId
                : (!cachedUserId().isEmpty() ? cachedUserId() : ConnectApps::newUserId());
        const QString known = record.valid() && !record.sessionId.isEmpty() ? record.sessionId : cachedSessionId();
        sessionFor(user, known, [this, gen, user](const ConnectApps::Error &error, const ConnectApps::Session &session) {
            if (gen != m_generation)
                return;
            if (!error.isEmpty()) {
                startFailed(error);
                return;
            }
            m_session = session;
            cacheSession(user, session.id);
            m_phase = QStringLiteral("ready");
            m_view = QStringLiteral("home");
            emit changed();
            loadHome();
            loadBots();
            updateReconcilePoll();
        });
    });
}

void ConnectAppsPage::retry() {
    m_phase.clear();
    start();
}

void ConnectAppsPage::startFailed(const ConnectApps::Error &error) {
    if (error.kind == QLatin1String("badKey") || error.kind == QLatin1String("noKey")) {
        m_phase = QStringLiteral("setup");
        m_setupNoticeTitle = tr("Key Not Accepted");
        m_setupNoticeText = tr("Composio didn’t accept the key saved on this computer. Paste a new one below.");
        m_setupNoticeError = true;
        findGatewayKey();
        emit changed();
        return;
    }
    m_phase = QStringLiteral("failed");
    if (error.kind == QLatin1String("network"))
        m_error = error.message + QLatin1Char(' ') + tr("Check your connection, then try again.");
    else
        m_error = error.message;
    emit changed();
}

void ConnectAppsPage::setupFailed(const QString &title, const QString &text) {
    m_settingUp = false;
    m_setupNoticeTitle = title;
    m_setupNoticeText = text;
    m_setupNoticeError = true;
    emit changed();
}

void ConnectAppsPage::findGatewayKey() {
    if (m_findingGatewayKey || !m_bots || !m_client || m_client->status() != GatewayClient::Status::Connected)
        return;
    const QList<BotModel::Bot> bots = visibleBots();
    if (bots.isEmpty())
        return;
    m_findingGatewayKey = true;
    QStringList profiles;
    for (const BotModel::Bot &bot : bots)
        profiles << bot.profile;
    const int gen = ++m_generation;
    runBatched<QString>(profiles, 3, [this, gen](const QString &profile, std::function<void()> next) {
        if (gen != m_generation) {
            next();
            return;
        }
        m_client->call(QStringLiteral("mcp.servers.list"), QJsonObject{{QStringLiteral("profile"), profile}},
                       [this, gen, profile, next](const QJsonValue &result, const QJsonObject &error) {
            if (gen == m_generation && error.isEmpty()) {
                for (const QJsonValue &value : result.toObject().value(QStringLiteral("servers")).toArray()) {
                    const QJsonObject row = value.toObject();
                    if (row.value(QStringLiteral("name")).toString() == ConnectApps::ServerName
                            && (!row.value(QStringLiteral("url")).toString().isEmpty()
                                || row.value(QStringLiteral("transport")).toString() == QLatin1String("http"))) {
                        m_gatewayKeyProfile = profile;
                        break;
                    }
                }
            }
            next();
        });
    }, [this, gen] {
        if (gen != m_generation)
            return;
        m_findingGatewayKey = false;
        emit changed();
    });
}

void ConnectAppsPage::setUp(const QString &typed) {
    if (m_settingUp)
        return;
    const QString key = typed.trimmed();
    m_settingUp = true;
    m_setupNoticeTitle.clear();
    m_setupNoticeText.clear();
    m_setupNoticeError = false;
    emit changed();
    if (!ConnectApps::plausibleKey(key)) {
        setupFailed(tr("Key Not Accepted"), tr("That doesn’t look like a Composio key."));
        return;
    }
    finishSetupWithKey(key);
}

void ConnectAppsPage::finishSetupWithKey(const QString &key) {
    fetchRecord([this, key](bool, const ConnectApps::Record &record) {
        m_record = record;
        m_recordLoaded = true;
        const QString user = record.valid() ? record.userId
                : (!cachedUserId().isEmpty() ? cachedUserId() : ConnectApps::newUserId());
        const QString known = record.valid() && !record.sessionId.isEmpty() ? record.sessionId : cachedSessionId();
        m_composio->checkKey(key, user, known, [this, key, user, known](const ConnectApps::Error &error, const QJsonValue &body) {
            if (!error.isEmpty()) {
                setupFailed(error.kind == QLatin1String("badKey") ? tr("Key Not Accepted") : tr("Couldn’t Set Up Composio"), error.message);
                return;
            }
            const ConnectApps::Session made = ConnectApps::readSession(body);
            if (!made.valid()) {
                setupFailed(tr("Couldn’t Set Up Composio"), ConnectApps::Error::problem().message);
                return;
            }
            if (!m_secrets || !m_secrets->store(ConnectApps::KeyName, key)) {
                setupFailed(tr("Couldn’t Set Up Composio"), tr("This computer couldn’t save the key."));
                return;
            }
            if (made.id != known)
                noteMultiAccount(made);
            m_settingUp = false;
            m_keySaved = true;
            m_keyHint = key.right(4);
            m_setupNoticeTitle.clear();
            m_setupNoticeText.clear();
            m_setupNoticeError = false;
            m_session = made;
            cacheSession(user, made.id);
            m_phase = QStringLiteral("ready");
            m_view = QStringLiteral("home");
            emit changed();
            loadHome();
            loadBots();
            scheduleReconcile();
            updateReconcilePoll();
        });
    });
}

void ConnectAppsPage::useGatewayKey() {
    if (m_settingUp || m_gatewayKeyProfile.isEmpty() || !m_client)
        return;
    m_settingUp = true;
    m_setupNoticeTitle.clear();
    m_setupNoticeText.clear();
    m_setupNoticeError = false;
    emit changed();
    const QString profile = m_gatewayKeyProfile;
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("profile"), profile);
    m_client->post(QStringLiteral("/api/env/reveal"), query, QJsonObject{{QStringLiteral("key"), ConnectApps::KeyEnv}},
                   [this, profile](int status, const QByteArray &body) {
        if (!m_settingUp)
            return;
        const QJsonObject answer = QJsonDocument::fromJson(body).object();
        if (status == 404) {
            setupFailed(tr("Couldn’t Set Up Composio"), tr("No bot on your gateway holds a Composio key now. Paste yours instead."));
            return;
        }
        if (status == 429) {
            setupFailed(tr("Couldn’t Set Up Composio"), tr("Your gateway is busy. Wait half a minute, then try again."));
            return;
        }
        const QString value = answer.value(QStringLiteral("value")).toString().trimmed();
        if (status != 200 || answer.value(QStringLiteral("ok")) == QJsonValue(false)) {
            setupFailed(tr("Couldn’t Set Up Composio"), restDetail(status, body, tr("Your gateway didn’t answer.")));
            return;
        }
        if (value.isEmpty()) {
            setupFailed(tr("Couldn’t Set Up Composio"), tr("No bot on your gateway holds a Composio key now. Paste yours instead."));
            return;
        }
        m_gatewayKeyProfile = profile;
        finishSetupWithKey(value);
    });
}

void ConnectAppsPage::showPasteNotice(const QString &kind) {
    m_settingUp = false;
    if (kind == QLatin1String("failed")) {
        m_setupNoticeTitle = tr("Couldn’t Paste");
        m_setupNoticeText = tr("Tap the field and paste the key there instead.");
    } else {
        m_setupNoticeTitle = tr("Nothing to Paste");
        m_setupNoticeText = tr("Copy your key in Composio first, then tap Paste.");
    }
    m_setupNoticeError = false;
    emit changed();
}

void ConnectAppsPage::fetchRecord(std::function<void(bool, const ConnectApps::Record &)> done) {
    if (!m_client || m_client->status() != GatewayClient::Status::Connected) {
        done(false, {});
        return;
    }
    m_client->call(QStringLiteral("profiles.list"), QJsonObject{{QStringLiteral("include_sessions"), false}},
                   [done](const QJsonValue &result, const QJsonObject &error) {
        if (!error.isEmpty()) {
            done(false, {});
            return;
        }
        const QJsonObject answer = result.toObject();
        QJsonArray rows = answer.value(QStringLiteral("profiles")).toArray();
        if (rows.isEmpty() && result.isArray())
            rows = result.toArray();
        ConnectApps::Record record;
        for (const QJsonValue &value : rows) {
            const QJsonObject row = value.toObject();
            if (row.value(QStringLiteral("name")).toString().trimmed() == QLatin1String("default")) {
                record = ConnectApps::readRecord(row.value(QStringLiteral("ui_meta")).toObject().value(ConnectApps::RecordKey));
                break;
            }
        }
        done(true, record);
    });
}

void ConnectAppsPage::writeRecord(const ConnectApps::Record &record, std::function<void(const QString &error)> done) {
    if (!m_client || m_client->status() != GatewayClient::Status::Connected) {
        done(tr("Your gateway isn’t connected."));
        return;
    }
    m_client->call(QStringLiteral("profiles.configure"),
                   QJsonObject{{QStringLiteral("name"), QStringLiteral("default")},
                               {QStringLiteral("ui_meta"), QJsonObject{{ConnectApps::RecordKey, ConnectApps::recordJson(record)}}}},
                   [done](const QJsonValue &result, const QJsonObject &error) {
        if (!error.isEmpty()) {
            done(error.value(QStringLiteral("message")).toString().trimmed());
            return;
        }
        if (result.toObject().value(QStringLiteral("applied")).toObject().value(QStringLiteral("ui_meta")) != QJsonValue(true)) {
            done(tr("This gateway couldn’t save the Connect Apps setting."));
            return;
        }
        done(QString());
    });
}

void ConnectAppsPage::clearRecord(std::function<void(const QString &error)> done) {
    if (!m_client || m_client->status() != GatewayClient::Status::Connected) {
        done(tr("Your gateway isn’t connected."));
        return;
    }
    m_client->call(QStringLiteral("profiles.configure"),
                   QJsonObject{{QStringLiteral("name"), QStringLiteral("default")},
                               {QStringLiteral("ui_meta"), QJsonObject{{ConnectApps::RecordKey, QJsonValue(QJsonValue::Null)}}}},
                   [done](const QJsonValue &result, const QJsonObject &error) {
        if (!error.isEmpty()) {
            done(error.value(QStringLiteral("message")).toString().trimmed());
            return;
        }
        if (result.toObject().value(QStringLiteral("applied")).toObject().value(QStringLiteral("ui_meta")) != QJsonValue(true)) {
            done(tr("This gateway couldn’t save the Connect Apps setting."));
            return;
        }
        done(QString());
    });
}

void ConnectAppsPage::sessionFor(const QString &user, const QString &known,
                                 std::function<void(const ConnectApps::Error &, const ConnectApps::Session &)> done) {
    if (!known.isEmpty()) {
        m_composio->readSession(known, [this, user, done](const ConnectApps::Error &error, const QJsonValue &body) {
            if (error.kind != QLatin1String("notFound")) {
                if (!error.isEmpty()) {
                    done(error, {});
                    return;
                }
                const ConnectApps::Session session = ConnectApps::readSession(body);
                if (!session.valid()) {
                    done(ConnectApps::Error::problem(), {});
                    return;
                }
                done({}, session);
                return;
            }
            createdSession(user, done);
        });
    } else {
        createdSession(user, done);
    }
}

void ConnectAppsPage::createdSession(const QString &user,
                                     std::function<void(const ConnectApps::Error &, const ConnectApps::Session &)> done) {
    m_composio->createSession(user, [this, done](const ConnectApps::Error &error, const QJsonValue &body) {
        if (!error.isEmpty()) {
            done(error, {});
            return;
        }
        const ConnectApps::Session made = ConnectApps::readSession(body);
        if (!made.valid()) {
            done(ConnectApps::Error::problem(), {});
            return;
        }
        noteMultiAccount(made);
        done({}, made);
    });
}

// ---- Home, search, browse

void ConnectAppsPage::setQuery(const QString &query) {
    if (query == m_query)
        return;
    m_query = query;
    ++m_searchGeneration;
    m_searchTimer.stop();
    m_resultsLoaded = false;
    m_results.clear();
    m_searchError.clear();
    if (query.trimmed().isEmpty()) {
        emit changed();
        return;
    }
    emit changed();
    m_searchTimer.start(qMax(0, m_searchDebounceMs));
}

bool ConnectAppsPage::shownToolkit(const ConnectApps::Toolkit &toolkit) const {
    return !ConnectApps::hidden(toolkit, m_needsOwnApp, m_ownAuthConfigs);
}

QString ConnectAppsPage::logoUrl(const QString &slug, const QString &logo) const {
    const QUrl loopback = m_logoBase.isValid() ? m_logoBase : m_base;
    const bool isLoopback = loopback.isValid()
            && (loopback.host() == QLatin1String("127.0.0.1") || loopback.host() == QLatin1String("localhost")
                || loopback.host() == QLatin1String("::1"));
    if (isLoopback)
        return loopback.toString(QUrl::StripTrailingSlash) + QStringLiteral("/__mock/logo/")
                + QString::fromLatin1(QUrl::toPercentEncoding(slug));
    const QUrl given(logo);
    if (given.isValid() && given.scheme() == QLatin1String("https") && !given.host().isEmpty() && given.userInfo().isEmpty())
        return given.toString();
    return QStringLiteral("https://logos.composio.dev/api/") + QString::fromLatin1(QUrl::toPercentEncoding(slug));
}

QVariantMap ConnectAppsPage::toolkitRow(const ConnectApps::Toolkit &toolkit) const {
    return QVariantMap{
        {QStringLiteral("slug"), toolkit.slug},
        {QStringLiteral("name"), toolkit.name},
        {QStringLiteral("description"), toolkit.description},
        {QStringLiteral("logoUrl"), logoUrl(toolkit.slug, toolkit.logo)},
        {QStringLiteral("connected"), toolkit.connected()},
        {QStringLiteral("needsSignIn"), toolkit.needsSignIn()},
        {QStringLiteral("noAuth"), toolkit.noAuth},
        {QStringLiteral("createdAt"), toolkit.account ? toolkit.account->createdAt : QString()},
        {QStringLiteral("connectedDate"), ConnectApps::connectedDate(toolkit.account ? toolkit.account->createdAt : QString(), true)},
        {QStringLiteral("connectedDateLong"), ConnectApps::connectedDate(toolkit.account ? toolkit.account->createdAt : QString(), false)},
    };
}

QVariantList ConnectAppsPage::connectedApps() const {
    QVariantList out;
    for (const ConnectApps::Toolkit &toolkit : m_connected)
        out << toolkitRow(toolkit);
    return out;
}

QVariantList ConnectAppsPage::popularApps() const {
    QSet<QString> taken;
    for (const ConnectApps::Toolkit &toolkit : m_connected)
        if (toolkit.connected())
            taken.insert(toolkit.slug);
    const QHash<QString, int> order = [this] {
        QHash<QString, int> out;
        const QStringList slugs = ConnectApps::popularSlugs();
        for (int i = 0; i < slugs.size(); ++i)
            out.insert(slugs.at(i), i);
        return out;
    }();
    QList<ConnectApps::Toolkit> list;
    for (const ConnectApps::Toolkit &toolkit : m_popular)
        if (!taken.contains(toolkit.slug) && shownToolkit(toolkit))
            list << toolkit;
    std::stable_sort(list.begin(), list.end(), [&order](const ConnectApps::Toolkit &a, const ConnectApps::Toolkit &b) {
        return order.value(a.slug, 99) < order.value(b.slug, 99);
    });
    QVariantList out;
    for (int i = 0; i < list.size() && i < 8; ++i)
        out << toolkitRow(list.at(i));
    return out;
}

QVariantList ConnectAppsPage::searchResults() const {
    QVariantList out;
    if (!m_resultsLoaded || !m_searchError.isEmpty())
        return out;
    for (const ConnectApps::Toolkit &toolkit : m_results)
        if (shownToolkit(toolkit))
            out << toolkitRow(toolkit);
    return out;
}

QVariantList ConnectAppsPage::categories() const {
    QVariantList out;
    for (const ConnectApps::Category &category : ConnectApps::categories())
        out << QVariantMap{{QStringLiteral("id"), category.id}, {QStringLiteral("title"), category.title},
                           {QStringLiteral("glyph"), category.glyph}, {QStringLiteral("color"), category.color}};
    return out;
}

QVariantList ConnectAppsPage::heroApps() const {
    static const QHash<QString, QString> names{{QStringLiteral("gmail"), QStringLiteral("Gmail")},
                                               {QStringLiteral("googlecalendar"), QStringLiteral("Google Calendar")},
                                               {QStringLiteral("github"), QStringLiteral("GitHub")},
                                               {QStringLiteral("slack"), QStringLiteral("Slack")},
                                               {QStringLiteral("notion"), QStringLiteral("Notion")}};
    QVariantList out;
    for (const QString &slug : ConnectApps::heroSlugs())
        out << QVariantMap{{QStringLiteral("slug"), slug}, {QStringLiteral("name"), names.value(slug, slug)},
                           {QStringLiteral("logoUrl"), logoUrl(slug, QString())}};
    return out;
}

void ConnectAppsPage::refreshHome() {
    if (m_phase != QLatin1String("ready"))
        return;
    loadHome();
    loadBots();
}

void ConnectAppsPage::loadSignInRules() {
    if (m_signInRulesLoaded && QDateTime::currentMSecsSinceEpoch() - m_signInRulesAt < 10 * 60 * 1000)
        return;
    if (!m_composio)
        return;
    struct State {
        bool catalogDone = false;
        bool configDone = false;
        bool failed = false;
        QSet<QString> catalog;
        QSet<QString> configured;
    };
    auto state = QSharedPointer<State>::create();
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const QJsonObject savedCatalog = m_saved.value(QStringLiteral("catalog")).toObject();
    const qint64 at = savedCatalog.value(QStringLiteral("at")).toVariant().toLongLong();
    bool needCatalog = true;
    if (at > 0 && now - at < 24LL * 60 * 60 * 1000) {
        for (const QJsonValue &v : savedCatalog.value(QStringLiteral("slugs")).toArray())
            state->catalog.insert(v.toString());
        state->catalogDone = true;
        needCatalog = false;
    }
    auto finish = [this, state] {
        if (!state->catalogDone || !state->configDone)
            return;
        if (state->failed) {
            m_signInRulesLoaded = false;
            return;
        }
        m_needsOwnApp = state->catalog;
        m_ownAuthConfigs = state->configured;
        m_signInRulesLoaded = true;
        m_signInRulesAt = QDateTime::currentMSecsSinceEpoch();
        emit changed();
    };
    if (needCatalog) {
        m_composio->appsNeedingOwnSignIn([this, state, finish, now](const ConnectApps::Error &error, const QJsonValue &body) {
            state->catalogDone = true;
            if (!error.isEmpty()) {
                state->failed = true;
                finish();
                return;
            }
            for (const QJsonValue &v : body.toArray())
                state->catalog.insert(v.toString());
            QStringList sorted = state->catalog.values();
            sorted.sort();
            saveSection(QStringLiteral("catalog"), QJsonObject{{QStringLiteral("at"), now},
                                                               {QStringLiteral("slugs"), QJsonArray::fromStringList(sorted)}});
            finish();
        });
    }
    m_composio->appsWithOwnAuthConfig([this, state, finish](const ConnectApps::Error &error, const QJsonValue &body) {
        state->configDone = true;
        if (!error.isEmpty()) {
            state->failed = true;
            finish();
            return;
        }
        for (const QJsonValue &value : body.toObject().value(QStringLiteral("items")).toArray()) {
            const QJsonObject row = value.toObject();
            if (row.value(QStringLiteral("status")).toString().trimmed().toUpper() == QLatin1String("DISABLED"))
                continue;
            const QString slug = row.value(QStringLiteral("toolkit")).toObject().value(QStringLiteral("slug")).toString().trimmed().toLower();
            if (!slug.isEmpty())
                state->configured.insert(slug);
        }
        finish();
    });
}

void ConnectAppsPage::loadHome() {
    if (!m_session.valid() || !m_composio)
        return;
    loadSignInRules();
    loadConnected();
    loadPopular();
}

void ConnectAppsPage::loadConnected() {
    if (!m_session.valid() || !m_composio)
        return;
    const int gen = ++m_homeGeneration;
    m_connectedError.clear();
    auto all = QSharedPointer<QList<ConnectApps::Toolkit>>::create();
    auto seen = QSharedPointer<QSet<QString>>::create();
    auto cursor = QSharedPointer<QString>::create();
    auto pages = QSharedPointer<int>::create(0);
    auto self = QSharedPointer<std::function<void()>>::create();
    *self = [this, gen, all, seen, cursor, pages, self]() {
        if (gen != m_homeGeneration)
            return;
        if (*pages >= 10) {
            QList<ConnectApps::Toolkit> rows = *all;
            std::sort(rows.begin(), rows.end(), [](const ConnectApps::Toolkit &a, const ConnectApps::Toolkit &b) {
                return a.name.compare(b.name, Qt::CaseInsensitive) < 0;
            });
            m_connected = rows;
            m_connectedLoaded = true;
            m_connectedError.clear();
            emit changed();
            return;
        }
        (*pages)++;
        const bool first = *pages == 1;
        m_composio->toolkits(m_session.id, QString(), {}, *cursor, 50, true,
            [this, gen, all, seen, cursor, self, first](const ConnectApps::Error &error, const QJsonValue &body) {
            if (gen != m_homeGeneration)
                return;
            if (!error.isEmpty()) {
                m_connectedError = error.message;
                m_connectedLoaded = true;
                if (first)
                    m_connected.clear();
                emit changed();
                return;
            }
            const QJsonObject obj = body.toObject();
            for (const QJsonValue &value : obj.value(QStringLiteral("items")).toArray()) {
                const ConnectApps::Toolkit toolkit = ConnectApps::readToolkit(value);
                if (toolkit.slug.isEmpty() || !toolkit.connected() || seen->contains(toolkit.slug))
                    continue;
                seen->insert(toolkit.slug);
                all->append(toolkit);
            }
            const QJsonValue next = obj.value(QStringLiteral("next_cursor"));
            *cursor = next.isDouble() ? QString::number(next.toDouble()) : next.toString().trimmed();
            if (cursor->isEmpty()) {
                QList<ConnectApps::Toolkit> rows = *all;
                std::sort(rows.begin(), rows.end(), [](const ConnectApps::Toolkit &a, const ConnectApps::Toolkit &b) {
                    return a.name.compare(b.name, Qt::CaseInsensitive) < 0;
                });
                m_connected = rows;
                m_connectedLoaded = true;
                m_connectedError.clear();
                emit changed();
            } else {
                (*self)();
            }
        });
    };
    (*self)();
}

void ConnectAppsPage::loadPopular() {
    if (!m_session.valid() || !m_composio)
        return;
    const int gen = m_homeGeneration;
    const QStringList slugs = ConnectApps::popularSlugs();
    m_composio->toolkits(m_session.id, QString(), slugs, QString(), 30, false,
        [this, gen](const ConnectApps::Error &error, const QJsonValue &body) {
        if (gen != m_homeGeneration)
            return;
        m_popularLoaded = true;
        if (!error.isEmpty()) {
            if (m_popular.isEmpty())
                m_popular.clear();
            emit changed();
            return;
        }
        const QStringList orderSlugs = ConnectApps::popularSlugs();
        QHash<QString, int> order;
        for (int i = 0; i < orderSlugs.size(); ++i)
            order.insert(orderSlugs.at(i), i);
        QList<ConnectApps::Toolkit> rows;
        for (const QJsonValue &value : body.toObject().value(QStringLiteral("items")).toArray()) {
            const ConnectApps::Toolkit toolkit = ConnectApps::readToolkit(value);
            if (!toolkit.slug.isEmpty())
                rows << toolkit;
        }
        std::stable_sort(rows.begin(), rows.end(), [&order](const ConnectApps::Toolkit &a, const ConnectApps::Toolkit &b) {
            return order.value(a.slug, 99) < order.value(b.slug, 99);
        });
        m_popular = rows;
        emit changed();
    });
}

void ConnectAppsPage::runSearch() {
    if (!m_session.valid() || m_query.trimmed().isEmpty())
        return;
    const int gen = m_searchGeneration;
    const QString query = m_query.trimmed();
    m_searchError.clear();
    m_resultsLoaded = false;
    emit changed();
    m_composio->toolkits(m_session.id, query, {}, QString(), 30, false,
        [this, gen](const ConnectApps::Error &error, const QJsonValue &body) {
        if (gen != m_searchGeneration)
            return;
        if (!error.isEmpty()) {
            m_searchError = error.message;
            m_results.clear();
            m_resultsLoaded = true;
            emit changed();
            return;
        }
        QList<ConnectApps::Toolkit> rows;
        for (const QJsonValue &value : body.toObject().value(QStringLiteral("items")).toArray()) {
            const ConnectApps::Toolkit toolkit = ConnectApps::readToolkit(value);
            if (!toolkit.slug.isEmpty())
                rows << toolkit;
        }
        m_results = rows;
        m_resultsLoaded = true;
        m_searchError.clear();
        emit changed();
    });
}

ConnectApps::Toolkit *ConnectAppsPage::findToolkit(const QString &slug) {
    for (ConnectApps::Toolkit &toolkit : m_connected)
        if (toolkit.slug == slug)
            return &toolkit;
    for (ConnectApps::Toolkit &toolkit : m_popular)
        if (toolkit.slug == slug)
            return &toolkit;
    for (ConnectApps::Toolkit &toolkit : m_results)
        if (toolkit.slug == slug)
            return &toolkit;
    for (ConnectApps::Toolkit &toolkit : m_categoryAppsAll)
        if (toolkit.slug == slug)
            return &toolkit;
    for (ConnectApps::Toolkit &toolkit : m_allApps)
        if (toolkit.slug == slug)
            return &toolkit;
    if (m_appToolkit.slug == slug)
        return &m_appToolkit;
    return nullptr;
}

const ConnectApps::Toolkit *ConnectAppsPage::currentToolkit() const {
    return m_appOpen ? &m_appToolkit : nullptr;
}

ConnectApps::Toolkit *ConnectAppsPage::currentToolkit() {
    return m_appOpen ? &m_appToolkit : nullptr;
}

void ConnectAppsPage::moveToView(const QString &view) {
    if (m_view == view)
        return;
    if (m_view == QLatin1String("app") && view != QLatin1String("app") && view != QLatin1String("account")
            && view != QLatin1String("actions"))
        cancelConnect();
    m_view = view;
    emit changed();
}

void ConnectAppsPage::openCategory(const QString &id) {
    const QList<ConnectApps::Category> all = ConnectApps::categories();
    const auto it = std::find_if(all.cbegin(), all.cend(), [&](const ConnectApps::Category &c) { return c.id == id; });
    if (it == all.cend())
        return;
    m_categoryId = it->id;
    m_categoryTitle = it->title;
    m_categoryFilter.clear();
    m_categoryLoaded = false;
    m_categoryLoading = false;
    m_categoryError.clear();
    m_categoryAppsAll.clear();
    m_view = QStringLiteral("category");
    emit changed();
    loadSignInRules();
    loadCategory();
}

void ConnectAppsPage::retryCategory() {
    if (m_categoryId.isEmpty())
        return;
    m_categoryError.clear();
    m_categoryLoaded = false;
    loadCategory();
}

void ConnectAppsPage::loadCategory() {
    if (!m_session.valid() || m_categoryId.isEmpty())
        return;
    const QList<ConnectApps::Category> all = ConnectApps::categories();
    const auto it = std::find_if(all.cbegin(), all.cend(), [&](const ConnectApps::Category &c) { return c.id == m_categoryId; });
    if (it == all.cend())
        return;
    ++m_categoryGeneration;
    const int gen = m_categoryGeneration;
    m_categoryLoading = true;
    m_categoryError.clear();
    emit changed();
    m_composio->toolkits(m_session.id, QString(), it->slugs, QString(), 30, false,
        [this, gen](const ConnectApps::Error &error, const QJsonValue &body) {
        if (gen != m_categoryGeneration)
            return;
        m_categoryLoading = false;
        m_categoryLoaded = true;
        if (!error.isEmpty()) {
            m_categoryError = error.message;
            m_categoryAppsAll.clear();
            emit changed();
            return;
        }
        const QList<ConnectApps::Category> categories = ConnectApps::categories();
        const auto found = std::find_if(categories.cbegin(), categories.cend(), [&](const ConnectApps::Category &c) { return c.id == m_categoryId; });
        QStringList slugs = found != categories.cend() ? found->slugs : QStringList();
        QHash<QString, int> order;
        for (int i = 0; i < slugs.size(); ++i)
            order.insert(slugs.at(i), i);
        QList<ConnectApps::Toolkit> rows;
        for (const QJsonValue &value : body.toObject().value(QStringLiteral("items")).toArray()) {
            const ConnectApps::Toolkit toolkit = ConnectApps::readToolkit(value);
            if (!toolkit.slug.isEmpty())
                rows << toolkit;
        }
        std::stable_sort(rows.begin(), rows.end(), [&order](const ConnectApps::Toolkit &a, const ConnectApps::Toolkit &b) {
            return order.value(a.slug, 99) < order.value(b.slug, 99);
        });
        m_categoryAppsAll = rows;
        m_categoryError.clear();
        emit changed();
    });
}

void ConnectAppsPage::setCategoryFilter(const QString &filter) {
    if (filter == m_categoryFilter)
        return;
    m_categoryFilter = filter;
    emit changed();
}

QVariantList ConnectAppsPage::categoryApps() const {
    QVariantList out;
    if (m_categoryError.length() > 0 && !m_categoryLoaded)
        return out;
    const QString filter = m_categoryFilter.trimmed();
    for (const ConnectApps::Toolkit &toolkit : m_categoryAppsAll) {
        if (!shownToolkit(toolkit))
            continue;
        if (!filter.isEmpty() && !toolkit.name.contains(filter, Qt::CaseInsensitive))
            continue;
        out << toolkitRow(toolkit);
    }
    return out;
}

void ConnectAppsPage::openAllApps() {
    m_allQuery.clear();
    m_allSearchTimer.stop();
    m_allApps.clear();
    m_allAppsNext.clear();
    m_allAppsLoaded = false;
    m_allAppsLoadingMore = false;
    m_allAppsError.clear();
    ++m_allGeneration;
    m_view = QStringLiteral("all");
    emit changed();
    loadSignInRules();
    loadAllPage(true);
}

void ConnectAppsPage::retryAllApps() {
    m_allAppsError.clear();
    loadAllPage(true);
}

void ConnectAppsPage::setAllQuery(const QString &query) {
    if (query == m_allQuery)
        return;
    m_allQuery = query;
    ++m_allGeneration;
    m_allSearchTimer.stop();
    m_allSearchTimer.start(qMax(0, m_searchDebounceMs));
    emit changed();
}

void ConnectAppsPage::showMoreApps() {
    loadAllPage(false);
}

void ConnectAppsPage::loadAllPage(bool reset) {
    if (!m_session.valid() || !m_composio)
        return;
    if (!reset && (m_allAppsLoadingMore || m_allAppsNext.isEmpty()))
        return;
    const int gen = m_allGeneration;
    const QString query = m_allQuery.trimmed();
    if (reset) {
        m_allApps.clear();
        m_allAppsNext.clear();
        m_allAppsError.clear();
        m_allAppsLoaded = false;
        m_allAppsLoadingMore = false;
    } else {
        m_allAppsLoadingMore = true;
    }
    emit changed();
    m_composio->toolkits(m_session.id, query, {}, reset ? QString() : m_allAppsNext, 30, false,
        [this, gen, reset](const ConnectApps::Error &error, const QJsonValue &body) {
        if (gen != m_allGeneration)
            return;
        if (error.kind.isEmpty()) {
            const QJsonObject obj = body.toObject();
            QSet<QString> have;
            if (!reset)
                for (const ConnectApps::Toolkit &t : m_allApps)
                    have.insert(t.slug);
            for (const QJsonValue &value : obj.value(QStringLiteral("items")).toArray()) {
                const ConnectApps::Toolkit toolkit = ConnectApps::readToolkit(value);
                if (toolkit.slug.isEmpty() || have.contains(toolkit.slug))
                    continue;
                have.insert(toolkit.slug);
                m_allApps << toolkit;
            }
            const QJsonValue next = obj.value(QStringLiteral("next_cursor"));
            m_allAppsNext = next.isDouble() ? QString::number(next.toDouble()) : next.toString().trimmed();
            m_allAppsError.clear();
        } else {
            m_allAppsError = error.message;
        }
        m_allAppsLoaded = true;
        m_allAppsLoadingMore = false;
        emit changed();
    });
}

QVariantList ConnectAppsPage::allApps() const {
    QVariantList out;
    for (const ConnectApps::Toolkit &toolkit : m_allApps)
        if (shownToolkit(toolkit))
            out << toolkitRow(toolkit);
    return out;
}

// ---- Bots and the shared record

QList<BotModel::Bot> ConnectAppsPage::visibleBots() const {
    QList<BotModel::Bot> rows;
    if (!m_bots)
        return rows;
    for (const BotModel::Bot &bot : m_bots->bots())
        if (!bot.hidden())
            rows << bot;
    std::stable_sort(rows.begin(), rows.end(), [](const BotModel::Bot &a, const BotModel::Bot &b) {
        if (a.profile == QLatin1String("default"))
            return true;
        if (b.profile == QLatin1String("default"))
            return false;
        const int cmp = a.name.compare(b.name, Qt::CaseInsensitive);
        if (cmp != 0)
            return cmp < 0;
        return a.profile < b.profile;
    });
    return rows;
}

QVariantList ConnectAppsPage::onBots() const {
    QVariantList out;
    for (const BotModel::Bot &bot : visibleBots()) {
        const BotState state = m_botStates.value(bot.profile);
        if (state.loaded && state.on && !state.failed)
            out << QVariantMap{{QStringLiteral("profile"), bot.profile}, {QStringLiteral("name"), bot.name},
                               {QStringLiteral("head"), Heads::source(bot.head)}};
    }
    return out;
}

int ConnectAppsPage::onBotCount() const {
    int count = 0;
    for (const BotModel::Bot &bot : visibleBots()) {
        const BotState state = m_botStates.value(bot.profile);
        if (state.loaded && state.on && !state.failed)
            ++count;
    }
    return count;
}

QVariantList ConnectAppsPage::botRows() const {
    QVariantList out;
    for (const BotModel::Bot &bot : visibleBots()) {
        const BotState state = m_botStates.value(bot.profile);
        out << QVariantMap{{QStringLiteral("profile"), bot.profile}, {QStringLiteral("name"), bot.name},
                           {QStringLiteral("head"), Heads::source(bot.head)}, {QStringLiteral("on"), state.loaded && state.on && !state.failed},
                           {QStringLiteral("loaded"), state.loaded}, {QStringLiteral("failed"), state.failed},
                           {QStringLiteral("failedOn"), state.failedOn}, {QStringLiteral("reason"), state.reason},
                           {QStringLiteral("busy"), m_botBusy.contains(bot.profile)}};
    }
    return out;
}

QString ConnectAppsPage::botsRowTitle() const {
    if (!m_botsLoaded)
        return tr("Checking bots…");
    if (m_record.allBots)
        return tr("Used by all bots");
    const QVariantList on = onBots();
    if (on.isEmpty())
        return tr("No bots use your apps yet");
    QStringList names;
    for (const QVariant &row : on)
        names << row.toMap().value(QStringLiteral("name")).toString();
    return tr("Used by %1").arg(ConnectApps::nameList(names));
}

QString ConnectAppsPage::botsRowSubtitle() const {
    if (!m_botsLoaded)
        return QString();
    const int total = int(visibleBots().size());
    if (m_record.allBots)
        return total == 1 ? tr("1 bot, including new ones") : tr("%1 bots, including new ones").arg(total);
    const int on = int(onBots().size());
    if (on == 0)
        return tr("Choose Bots");
    return total == 1 ? tr("%1 of 1 bot").arg(on) : tr("%1 of %2 bots").arg(on).arg(total);
}

bool ConnectAppsPage::botsRowChoose() const {
    return m_botsLoaded && !m_record.allBots && onBots().isEmpty();
}

void ConnectAppsPage::dismissBotsNotice() {
    if (m_botsNoticeTitle.isEmpty() && m_botsNoticeText.isEmpty())
        return;
    m_botsNoticeTitle.clear();
    m_botsNoticeText.clear();
    m_botsNoticeError = false;
    emit changed();
}

void ConnectAppsPage::openBots() {
    m_view = QStringLiteral("bots");
    emit changed();
    loadBots();
}

void ConnectAppsPage::loadBots() {
    if (!m_client || m_client->status() != GatewayClient::Status::Connected) {
        m_botsLoaded = true;
        emit changed();
        return;
    }
    const int gen = ++m_botsGeneration;
    fetchRecord([this, gen](bool, const ConnectApps::Record &record) {
        if (gen != m_botsGeneration)
            return;
        m_record = record;
        m_recordLoaded = true;
        const QList<BotModel::Bot> bots = visibleBots();
        QStringList profiles;
        for (const BotModel::Bot &bot : bots)
            profiles << bot.profile;
        auto working = QSharedPointer<QHash<QString, BotState>>::create(m_botStates);
        auto present = QSharedPointer<QSet<QString>>::create();
        runBatched<QString>(profiles, 3, [this, gen, working, present](const QString &profile, std::function<void()> next) {
            m_client->call(QStringLiteral("mcp.servers.list"), QJsonObject{{QStringLiteral("profile"), profile}},
                           [this, gen, profile, working, present, next](const QJsonValue &result, const QJsonObject &error) {
                if (gen == m_botsGeneration && error.isEmpty()) {
                    bool presentNow = false;
                    for (const QJsonValue &value : result.toObject().value(QStringLiteral("servers")).toArray()) {
                        if (value.toObject().value(QStringLiteral("name")).toString() == ConnectApps::ServerName) {
                            presentNow = true;
                            break;
                        }
                    }
                    if (presentNow)
                        present->insert(profile);
                    BotState state = working->value(profile);
                    if (!(state.failed && !presentNow)) {
                        state.loaded = true;
                        state.on = presentNow;
                        state.failed = false;
                        state.failedOn = false;
                        state.reason.clear();
                        working->insert(profile, state);
                    }
                }
                next();
            });
        }, [this, gen, working, present] {
            if (gen != m_botsGeneration)
                return;
            m_botStates = *working;
            m_botsLoaded = true;
            if (!present->isEmpty()) {
                QSet<QString> known;
                const QJsonObject all = m_saved.value(QStringLiteral("verified")).toObject();
                for (const QJsonValue &v : all.value(scopeKey()).toArray())
                    known.insert(v.toString());
                const int before = int(known.size());
                for (const QString &profile : *present)
                    known.insert(profile);
                if (known.size() != before)
                    writeVerified(known);
            }
            emit changed();
            updateReconcilePoll();
            if (m_record.allBots)
                scheduleReconcile();
        });
    });
}

void ConnectAppsPage::setEnv(const QString &key, const QString &value, const QString &profile,
                             std::function<void(const QString &error)> done) {
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("profile"), profile);
    m_client->send("PUT", QStringLiteral("/api/env"), query,
                   QJsonObject{{QStringLiteral("key"), key}, {QStringLiteral("value"), value}},
                   [done](int status, const QByteArray &body) {
        const QJsonObject answer = QJsonDocument::fromJson(body).object();
        if (status == 200 && answer.value(QStringLiteral("ok")) != QJsonValue(false)) {
            done(QString());
            return;
        }
        done(restDetail(status, body, tr("The gateway answered %1.").arg(status)));
    });
}

void ConnectAppsPage::deleteEnv(const QString &key, const QString &profile, std::function<void(const QString &error)> done) {
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("profile"), profile);
    m_client->send("DELETE", QStringLiteral("/api/env"), query, QJsonObject{{QStringLiteral("key"), key}},
                   [done](int status, const QByteArray &body) {
        const QJsonObject answer = QJsonDocument::fromJson(body).object();
        if ((status == 200 || status == 404) && answer.value(QStringLiteral("ok")) != QJsonValue(false)) {
            done(QString());
            return;
        }
        done(restDetail(status, body, tr("The gateway answered %1.").arg(status)));
    });
}

void ConnectAppsPage::mcpRemove(const QString &profile, std::function<void(const QString &error)> done) {
    m_client->call(QStringLiteral("mcp.servers.remove"),
                   QJsonObject{{QStringLiteral("profile"), profile}, {QStringLiteral("name"), ConnectApps::ServerName}},
                   [done](const QJsonValue &result, const QJsonObject &error) {
        if (!error.isEmpty()) {
            if (error.value(QStringLiteral("code")).toInt() == 4064) {
                done(QString());
                return;
            }
            done(error.value(QStringLiteral("message")).toString().trimmed());
            return;
        }
        const QJsonObject answer = result.toObject();
        if (answer.value(QStringLiteral("ok")) == QJsonValue(false)) {
            QString why = answer.value(QStringLiteral("detail")).toString().trimmed();
            if (why.isEmpty())
                why = answer.value(QStringLiteral("error")).toString().trimmed();
            done(why.isEmpty() ? tr("the gateway refused it.") : why);
            return;
        }
        done(QString());
    });
}

void ConnectAppsPage::mcpAdd(const QString &profile, const QJsonObject &config, std::function<void(const QString &error)> done) {
    m_client->call(QStringLiteral("mcp.servers.add"),
                   QJsonObject{{QStringLiteral("profile"), profile}, {QStringLiteral("name"), ConnectApps::ServerName},
                               {QStringLiteral("config"), config}},
                   [done](const QJsonValue &result, const QJsonObject &error) {
        if (!error.isEmpty()) {
            done(error.value(QStringLiteral("message")).toString().trimmed());
            return;
        }
        const QJsonObject answer = result.toObject();
        if (answer.value(QStringLiteral("ok")) == QJsonValue(false)) {
            QString why = answer.value(QStringLiteral("detail")).toString().trimmed();
            if (why.isEmpty())
                why = answer.value(QStringLiteral("error")).toString().trimmed();
            done(why.isEmpty() ? tr("the gateway refused it.") : why);
            return;
        }
        done(QString());
    });
}

void ConnectAppsPage::reloadMcp() {
    if (!m_client || m_client->status() != GatewayClient::Status::Connected)
        return;
    m_client->call(QStringLiteral("reload.mcp"), QJsonObject{{QStringLiteral("confirm"), true}});
}

void ConnectAppsPage::turnOn(const QString &profile, const QString &key, const QString &mcpUrl,
                             std::function<void(const QString &error)> done) {
    setEnv(ConnectApps::KeyEnv, key, profile, [this, profile, mcpUrl, done](const QString &error) {
        if (!error.isEmpty()) {
            done(error);
            return;
        }
        mcpRemove(profile, [this, profile, mcpUrl, done](const QString &removeError) {
            if (!removeError.isEmpty()) {
                done(removeError);
                return;
            }
            mcpAdd(profile, ConnectApps::entry(mcpUrl), [this, done](const QString &addError) {
                if (!addError.isEmpty()) {
                    done(addError);
                    return;
                }
                reloadMcp();
                done(QString());
            });
        });
    });
}

void ConnectAppsPage::turnOff(const QString &profile, std::function<void(const QString &error)> done) {
    mcpRemove(profile, [this, profile, done](const QString &removeError) {
        if (!removeError.isEmpty()) {
            done(removeError);
            return;
        }
        deleteEnv(ConnectApps::KeyEnv, profile, [this, done](const QString &envError) {
            if (!envError.isEmpty()) {
                done(envError);
                return;
            }
            reloadMcp();
            done(QString());
        });
    });
}

void ConnectAppsPage::applyBot(const QString &profile, bool on, std::function<void()> done) {
    if (!m_session.valid()) {
        BotState state = m_botStates.value(profile);
        state.loaded = true;
        state.on = false;
        state.failed = true;
        state.failedOn = on;
        state.reason = ConnectApps::Error::problem().message;
        m_botStates.insert(profile, state);
        emit changed();
        if (done)
            done();
        return;
    }
    auto finishFail = [this, profile, on, done](const QString &reason) {
        BotState state = m_botStates.value(profile);
        state.loaded = true;
        state.on = false;
        state.failed = true;
        state.failedOn = on;
        state.reason = reason.isEmpty() ? tr("the gateway refused it.") : reason;
        m_botStates.insert(profile, state);
        emit changed();
        if (done)
            done();
    };
    if (on) {
        QString key;
        if (m_secrets) {
            const std::optional<QString> stored = m_secrets->lookup(ConnectApps::KeyName);
            if (stored)
                key = *stored;
        }
        if (key.isEmpty()) {
            finishFail(tr("Add your Composio API key first."));
            return;
        }
        turnOn(profile, key, m_session.mcpUrl, [this, profile, done, finishFail](const QString &error) {
            if (!error.isEmpty()) {
                finishFail(error);
                return;
            }
            auto markOn = [this, profile, done]() {
                BotState state = m_botStates.value(profile);
                state.loaded = true;
                state.on = true;
                state.failed = false;
                state.failedOn = false;
                state.reason.clear();
                m_botStates.insert(profile, state);
                markVerified(profile);
                emit changed();
                if (done)
                    done();
            };
            if (!m_record.valid()) {
                ConnectApps::Record fresh;
                fresh.userId = m_session.userId.isEmpty() ? (!cachedUserId().isEmpty() ? cachedUserId() : ConnectApps::newUserId()) : m_session.userId;
                fresh.sessionId = m_session.id;
                fresh.allBots = false;
                writeRecord(fresh, [this, fresh, markOn, finishFail](const QString &error) {
                    if (!error.isEmpty()) {
                        finishFail(error);
                        return;
                    }
                    m_record = fresh;
                    m_recordLoaded = true;
                    markOn();
                });
            } else {
                markOn();
            }
        });
    } else {
        turnOff(profile, [this, profile, done, finishFail](const QString &error) {
            if (!error.isEmpty()) {
                finishFail(error);
                return;
            }
            markVerified(profile);
            BotState state = m_botStates.value(profile);
            state.loaded = true;
            state.on = false;
            state.failed = false;
            state.failedOn = false;
            state.reason.clear();
            m_botStates.insert(profile, state);
            emit changed();
            if (done)
                done();
        });
    }
}

void ConnectAppsPage::setBot(const QString &profile, bool on) {
    if (!m_client || m_client->status() != GatewayClient::Status::Connected || !m_session.valid())
        return;
    if (m_botBusy.contains(profile) || m_applyingAll)
        return;
    m_botBusy.insert(profile);
    emit changed();
    applyBot(profile, on, [this, profile] {
        m_botBusy.remove(profile);
        emit changed();
        updateReconcilePoll();
    });
}

void ConnectAppsPage::retryBot(const QString &profile) {
    const BotState state = m_botStates.value(profile);
    if (!state.failed)
        return;
    setBot(profile, state.failedOn);
}

void ConnectAppsPage::setAllBots(bool on) {
    if (!m_client || m_client->status() != GatewayClient::Status::Connected || !m_session.valid())
        return;
    if (m_applyingAll || m_moving)
        return;
    m_applyingAll = true;
    m_botsNoticeTitle.clear();
    m_botsNoticeText.clear();
    m_botsNoticeError = false;
    m_reconcileTimer.stop();
    emit changed();
    ConnectApps::Record next = m_record.valid() ? m_record : ConnectApps::Record{};
    if (next.userId.isEmpty())
        next.userId = m_session.userId.isEmpty() ? (!cachedUserId().isEmpty() ? cachedUserId() : ConnectApps::newUserId()) : m_session.userId;
    next.sessionId = m_session.id;
    next.allBots = on;
    writeRecord(next, [this, next, on](const QString &error) {
        if (!error.isEmpty()) {
            m_applyingAll = false;
            m_botsNoticeTitle = tr("Couldn’t Change All Bots");
            m_botsNoticeText = error;
            m_botsNoticeError = true;
            emit changed();
            updateReconcilePoll();
            return;
        }
        m_record = next;
        m_recordLoaded = true;
        emit changed();
        if (!on) {
            m_applyingAll = false;
            emit changed();
            updateReconcilePoll();
            return;
        }
        QStringList pending;
        for (const BotModel::Bot &bot : visibleBots()) {
            const BotState state = m_botStates.value(bot.profile);
            if (!(state.loaded && state.on && !state.failed))
                pending << bot.profile;
        }
        runBatched<QString>(pending, 3, [this](const QString &profile, std::function<void()> next) {
            if (!m_record.allBots) {
                BotState state = m_botStates.value(profile);
                state.loaded = true;
                state.on = false;
                state.failed = true;
                state.failedOn = true;
                state.reason = tr("All Bots was turned off.");
                m_botStates.insert(profile, state);
                emit changed();
                next();
                return;
            }
            m_botBusy.insert(profile);
            emit changed();
            applyBot(profile, true, [this, profile, next] {
                m_botBusy.remove(profile);
                emit changed();
                next();
            });
        }, [this, pending] {
            int failed = 0;
            for (const QString &profile : pending) {
                const BotState state = m_botStates.value(profile);
                if (state.failed)
                    ++failed;
            }
            m_applyingAll = false;
            if (failed > 0) {
                m_botsNoticeTitle = failed == 1 ? tr("1 Bot Not Updated Yet") : tr("%1 Bots Not Updated Yet").arg(failed);
                m_botsNoticeText = tr("Lookout tries them again the next time it opens. Each one says why below.");
                m_botsNoticeError = false;
            }
            emit changed();
            updateReconcilePoll();
        });
    });
}

// ---- The reconciler: a bot without Composio while All Bots is on gets it.

void ConnectAppsPage::reconcile() {
    if (m_reconciling || !m_client || m_client->status() != GatewayClient::Status::Connected)
        return;
    QString key;
    if (m_secrets) {
        const std::optional<QString> stored = m_secrets->lookup(ConnectApps::KeyName);
        if (stored)
            key = *stored;
    }
    if (key.isEmpty() || m_applyingAll || m_moving || m_reconcileTry >= 6)
        return;
    m_reconciling = true;
    auto backoff = [this]() {
        ++m_reconcileTry;
        if (m_reconcileTry < 6) {
            const int delay = int(30000LL * (1LL << (m_reconcileTry - 1)));
            m_reconcileTimer.start(qMin(delay, 30 * 60 * 1000));
        }
        updateReconcilePoll();
    };
    fetchRecord([this, key, backoff](bool ok, const ConnectApps::Record &record) {
        if (!ok) {
            m_reconciling = false;
            updateReconcilePoll();
            return;
        }
        m_record = record;
        m_recordLoaded = true;
        if (!record.valid() || !record.allBots || record.sessionId.isEmpty()) {
            m_reconciling = false;
            m_reconcileTry = 0;
            updateReconcilePoll();
            emit changed();
            return;
        }
        const QList<BotModel::Bot> bots = visibleBots();
        QStringList roster;
        for (const BotModel::Bot &bot : bots)
            roster << bot.profile;
        QSet<QString> ids;
        const QJsonObject all = m_saved.value(QStringLiteral("verified")).toObject();
        for (const QJsonValue &v : all.value(scopeKey()).toArray())
            ids.insert(v.toString());
        if (!roster.isEmpty()) {
            QSet<QString> pruned = ids;
            for (const QString &id : ids)
                if (!roster.contains(id))
                    pruned.remove(id);
            if (pruned != ids) {
                ids = pruned;
                writeVerified(ids);
            }
        }
        QStringList missing;
        for (const QString &profile : roster)
            if (!ids.contains(profile))
                missing << profile;
        if (missing.isEmpty()) {
            m_reconciling = false;
            m_reconcileTry = 0;
            updateReconcilePoll();
            return;
        }
        m_composio->readSession(record.sessionId, [this, key, missing, backoff](const ConnectApps::Error &error, const QJsonValue &body) {
            if (!error.isEmpty()) {
                m_reconciling = false;
                backoff();
                return;
            }
            const ConnectApps::Session session = ConnectApps::readSession(body);
            if (!session.valid()) {
                m_reconciling = false;
                backoff();
                return;
            }
            auto failed = QSharedPointer<bool>::create(false);
            auto doneProfiles = QSharedPointer<QStringList>::create();
            runBatched<QString>(missing, 2, [this, key, session, failed, doneProfiles](const QString &profile, std::function<void()> next) {
                turnOn(profile, key, session.mcpUrl, [this, profile, failed, doneProfiles, next](const QString &error) {
                    if (error.isEmpty())
                        doneProfiles->append(profile);
                    else
                        *failed = true;
                    Q_UNUSED(this);
                    next();
                });
            }, [this, failed, doneProfiles, backoff, session] {
                QSet<QString> current;
                const QJsonObject section = m_saved.value(QStringLiteral("verified")).toObject();
                for (const QJsonValue &v : section.value(scopeKey()).toArray())
                    current.insert(v.toString());
                for (const QString &profile : *doneProfiles)
                    current.insert(profile);
                writeVerified(current);
                m_reconciling = false;
                if (*failed)
                    backoff();
                else
                    m_reconcileTry = 0;
                updateReconcilePoll();
                emit changed();
                if (!*failed && !doneProfiles->isEmpty())
                    loadBots();
            });
        });
    });
}

// ---- An app's page, its actions, and its accounts

void ConnectAppsPage::clearAppState() {
    m_appOpen = false;
    m_appError.clear();
    m_appAccounts.clear();
    m_appTools.clear();
    m_appToolsLoaded = false;
    m_actionFilter.clear();
    m_accountId.clear();
    m_accountNotice.clear();
    m_disconnecting = false;
    m_accountBusy = false;
    m_busyAccountId.clear();
}

void ConnectAppsPage::openApp(const QString &slug) {
    ConnectApps::Toolkit *found = findToolkit(slug);
    if (!found) {
        clearAppState();
        m_appToolkit = {};
        m_appToolkit.slug = slug;
        m_appOpen = true;
        m_appError = tr("Composio doesn’t list this app any more.");
        moveToView(QStringLiteral("app"));
        return;
    }
    openToolkit(*found);
}

void ConnectAppsPage::openToolkit(const ConnectApps::Toolkit &toolkit) {
    if (m_connectPhase != QLatin1String("idle") && !m_connectPhase.isEmpty())
        cancelConnect();
    m_appToolkit = toolkit;
    m_appError.clear();
    m_appAccounts.clear();
    m_appTools.clear();
    m_appToolsLoaded = false;
    m_actionFilter.clear();
    m_accountId.clear();
    m_accountNotice.clear();
    m_disconnecting = false;
    m_accountBusy = false;
    m_busyAccountId.clear();
    m_connectOutcomeKind.clear();
    m_connectOutcome.clear();
    m_connectAdding = false;
    if (m_view != QLatin1String("app") && m_view != QLatin1String("actions") && m_view != QLatin1String("account"))
        m_appOrigin = m_view.isEmpty() ? QStringLiteral("home") : m_view;
    m_appOpen = true;
    readIdentities();
    ++m_appGeneration;
    ++m_identityGeneration;
    const int gen = m_appGeneration;
    m_view = QStringLiteral("app");
    emit changed();
    m_composio->toolsBoth(toolkit.slug, [this, gen, slug = toolkit.slug](const ConnectApps::Error &error, const QJsonValue &body) {
        if (gen != m_appGeneration || !m_appOpen || m_appToolkit.slug != slug)
            return;
        m_appTools.clear();
        m_appToolsLoaded = true;
        if (error.isEmpty()) {
            for (const QJsonValue &value : body.toObject().value(QStringLiteral("items")).toArray()) {
                const ConnectApps::Tool valueTool = ConnectApps::readTool(value);
                if (!valueTool.slug.isEmpty())
                    m_appTools << valueTool;
            }
        }
        emit changed();
    });
    // refreshApp is called below; it captures the current generation.
    const QString slug = toolkit.slug;
    m_composio->toolkits(m_session.id, QString(), QStringList{slug}, QString(), 5, false,
        [this, gen, slug](const ConnectApps::Error &error, const QJsonValue &body) {
        if (gen != m_appGeneration || !m_appOpen || m_appToolkit.slug != slug)
            return;
        if (error.isEmpty()) {
            for (const QJsonValue &value : body.toObject().value(QStringLiteral("items")).toArray()) {
                const ConnectApps::Toolkit fresh = ConnectApps::readToolkit(value);
                if (fresh.slug == slug) {
                    m_appToolkit = fresh;
                    m_appError.clear();
                    break;
                }
            }
        }
        emit changed();
        loadAppAccounts();
    });
}

void ConnectAppsPage::refreshApp() {
    if (!m_appOpen || m_appToolkit.slug.isEmpty() || !m_session.valid())
        return;
    const int gen = m_appGeneration;
    const QString slug = m_appToolkit.slug;
    m_composio->toolkits(m_session.id, QString(), QStringList{slug}, QString(), 5, false,
        [this, gen, slug](const ConnectApps::Error &error, const QJsonValue &body) {
        if (gen != m_appGeneration || !m_appOpen || m_appToolkit.slug != slug)
            return;
        if (error.isEmpty()) {
            bool found = false;
            for (const QJsonValue &value : body.toObject().value(QStringLiteral("items")).toArray()) {
                const ConnectApps::Toolkit fresh = ConnectApps::readToolkit(value);
                if (fresh.slug == slug) {
                    m_appToolkit = fresh;
                    m_appError.clear();
                    found = true;
                    break;
                }
            }
            if (!found)
                m_appError = tr("Composio doesn’t list this app any more.");
        } else {
            m_appError = error.message;
        }
        emit changed();
        loadAppAccounts();
    });
}

QVariantMap ConnectAppsPage::app() const {
    QVariantMap out;
    if (!m_appOpen)
        return out;
    out.insert(QStringLiteral("slug"), m_appToolkit.slug);
    out.insert(QStringLiteral("name"), m_appToolkit.name.isEmpty() ? m_appToolkit.slug : m_appToolkit.name);
    out.insert(QStringLiteral("description"), m_appToolkit.description);
    out.insert(QStringLiteral("logoUrl"), logoUrl(m_appToolkit.slug, m_appToolkit.logo));
    out.insert(QStringLiteral("noAuth"), m_appToolkit.noAuth);
    out.insert(QStringLiteral("connected"), m_appToolkit.connected());
    out.insert(QStringLiteral("needsSignIn"), m_appToolkit.needsSignIn());
    out.insert(QStringLiteral("fine"), m_appToolkit.account && m_appToolkit.account->isActive());
    out.insert(QStringLiteral("hasAccount"), m_appToolkit.account.has_value());
    out.insert(QStringLiteral("accountId"), m_appToolkit.account ? m_appToolkit.account->id : QString());
    out.insert(QStringLiteral("accountReason"), m_appToolkit.account ? m_appToolkit.account->reason : QString());
    out.insert(QStringLiteral("accountStatus"), m_appToolkit.account ? m_appToolkit.account->status : QString());
    out.insert(QStringLiteral("createdAt"), m_appToolkit.account ? m_appToolkit.account->createdAt : QString());
    out.insert(QStringLiteral("logo"), m_appToolkit.logo);
    return out;
}

QVariantList ConnectAppsPage::appTools() const {
    QVariantList out;
    for (const ConnectApps::Tool &tool : m_appTools)
        out << QVariantMap{{QStringLiteral("slug"), tool.slug}, {QStringLiteral("name"), tool.name},
                           {QStringLiteral("description"), tool.description}};
    return out;
}

QVariantList ConnectAppsPage::tryItPrompts() const {
    QVariantList out;
    if (m_appToolkit.slug.isEmpty())
        return out;
    for (const QString &prompt : ConnectApps::tryItPrompts(m_appToolkit.slug, m_appToolkit.name))
        out << prompt;
    return out;
}

void ConnectAppsPage::openActions() {
    if (!m_appOpen)
        return;
    m_actionFilter.clear();
    m_view = QStringLiteral("actions");
    emit changed();
}

void ConnectAppsPage::setActionFilter(const QString &filter) {
    if (filter == m_actionFilter)
        return;
    m_actionFilter = filter;
    emit changed();
}

QVariantList ConnectAppsPage::actionRows() const {
    QVariantList out;
    const QString filter = m_actionFilter.trimmed();
    for (const ConnectApps::Tool &tool : m_appTools) {
        if (!filter.isEmpty() && !tool.name.contains(filter, Qt::CaseInsensitive)
                && !tool.description.contains(filter, Qt::CaseInsensitive))
            continue;
        out << QVariantMap{{QStringLiteral("slug"), tool.slug}, {QStringLiteral("name"), tool.name},
                           {QStringLiteral("description"), tool.description}};
    }
    return out;
}

QString ConnectAppsPage::userId() const {
    if (m_record.valid() && !m_record.userId.isEmpty())
        return m_record.userId;
    if (!m_session.userId.isEmpty())
        return m_session.userId;
    return cachedUserId();
}

void ConnectAppsPage::loadAppAccounts() {
    const QString slug = m_appToolkit.slug;
    const int gen = m_appGeneration;
    if (slug.isEmpty() || !m_appToolkit.connected()) {
        setAccounts(slug, {});
        return;
    }
    const QString user = userId();
    if (user.isEmpty())
        return;
    m_composio->accounts(user, slug, [this, gen, slug](const ConnectApps::Error &error, const QJsonValue &body) {
        if (gen != m_appGeneration || !m_appOpen || m_appToolkit.slug != slug)
            return;
        if (!error.isEmpty())
            return;
        QList<ConnectApps::Account> rows;
        for (const QJsonValue &value : body.toObject().value(QStringLiteral("items")).toArray()) {
            const ConnectApps::Account account = ConnectApps::readAccount(value);
            if (!account.id.isEmpty() && account.wasConnected())
                rows << account;
        }
        std::stable_sort(rows.begin(), rows.end(), [](const ConnectApps::Account &a, const ConnectApps::Account &b) {
            const QDateTime da = QDateTime::fromString(a.createdAt, Qt::ISODateWithMs).isValid()
                    ? QDateTime::fromString(a.createdAt, Qt::ISODateWithMs) : QDateTime::fromString(a.createdAt, Qt::ISODate);
            const QDateTime db = QDateTime::fromString(b.createdAt, Qt::ISODateWithMs).isValid()
                    ? QDateTime::fromString(b.createdAt, Qt::ISODateWithMs) : QDateTime::fromString(b.createdAt, Qt::ISODate);
            if (da.isValid() && db.isValid() && da != db)
                return da < db;
            return false;
        });
        setAccounts(slug, rows);
        if (!rows.isEmpty())
            loadIdentities(slug, rows);
        emit changed();
    });
}

void ConnectAppsPage::setAccounts(const QString &slug, const QList<ConnectApps::Account> &list) {
    if (slug != m_appToolkit.slug)
        return;
    readIdentities();
    if (!m_appAccounts.isEmpty()) {
        QSet<QString> ids;
        for (const ConnectApps::Account &account : list)
            ids.insert(account.id);
        bool changedIds = false;
        for (const ConnectApps::Account &old : m_appAccounts) {
            if (!ids.contains(old.id) && m_identities.contains(old.id)) {
                m_identities.remove(old.id);
                changedIds = true;
            }
        }
        if (changedIds)
            saveIdentities();
    }
    m_appAccounts = list;
    if (m_accountId.isEmpty() && m_view == QLatin1String("account"))
        m_view = QStringLiteral("app");
}

void ConnectAppsPage::loadIdentities(const QString &slug, const QList<ConnectApps::Account> &accounts, bool again) {
    readIdentities();
    const QString user = userId();
    if (!ConnectApps::whoAmITable(slug) || user.isEmpty())
        return;
    QStringList ask;
    for (const ConnectApps::Account &account : accounts)
        if (account.isActive() && (again || !m_identityAsked.contains(account.id)))
            ask << account.id;
    if (ask.isEmpty())
        return;
    for (const QString &id : ask)
        m_identityAsked.insert(id);
    const int gen = ++m_identityGeneration;
    auto found = QSharedPointer<int>::create(0);
    runBatched<QString>(ask, 4, [this, slug, user, found](const QString &id, std::function<void()> next) {
        m_composio->whoAmI(slug, id, user, [this, slug, id, found, next](const ConnectApps::Error &error, const QJsonValue &body) {
            if (!error.isEmpty()) {
                m_identityAsked.remove(id);
            } else {
                const ConnectApps::Identity identity = ConnectApps::readIdentity(body, slug);
                if (!identity.email.isEmpty() || !identity.name.isEmpty()) {
                    m_identities.insert(id, identity);
                    ++(*found);
                }
            }
            next();
        });
    }, [this, gen, found] {
        if (gen != m_identityGeneration)
            return;
        if (*found > 0)
            saveIdentities();
        emit changed();
    });
}

void ConnectAppsPage::setAccountNotice(const QString &notice) {
    if (notice == m_accountNotice)
        return;
    m_accountNotice = notice;
    emit changed();
}

QVariantList ConnectAppsPage::appAccounts() const {
    QVariantList out;
    for (int i = 0; i < m_appAccounts.size(); ++i)
        out << accountRow(m_appAccounts.at(i), i + 1);
    return out;
}

QVariantMap ConnectAppsPage::accountRow(const ConnectApps::Account &account, int number) const {
    const ConnectApps::Identity identity = m_identities.value(account.id);
    const QString title = ConnectApps::accountTitle(account, number, identity);
    QVariantMap out;
    out.insert(QStringLiteral("id"), account.id);
    out.insert(QStringLiteral("number"), number);
    out.insert(QStringLiteral("title"), title);
    out.insert(QStringLiteral("emailLine"), ConnectApps::accountEmailLine(account, identity));
    out.insert(QStringLiteral("email"), identity.email);
    out.insert(QStringLiteral("nameInApp"), identity.name);
    out.insert(QStringLiteral("alias"), account.alias);
    out.insert(QStringLiteral("shownAlias"), ConnectApps::shownAlias(account.alias));
    out.insert(QStringLiteral("needsSignIn"), account.needsSignIn());
    out.insert(QStringLiteral("active"), account.isActive());
    out.insert(QStringLiteral("status"), account.status);
    out.insert(QStringLiteral("statusLabel"), account.isActive() ? tr("Connected")
                                               : account.status.isEmpty() ? QString()
                                               : account.status.left(1).toUpper() + account.status.mid(1).toLower());
    out.insert(QStringLiteral("reason"), account.reason);
    out.insert(QStringLiteral("createdAt"), account.createdAt);
    out.insert(QStringLiteral("connectedDate"), ConnectApps::connectedDate(account.createdAt, false));
    out.insert(QStringLiteral("wordId"), account.wordId);
    out.insert(QStringLiteral("gone"), false);
    return out;
}

QVariantMap ConnectAppsPage::currentAccount() const {
    for (int i = 0; i < m_appAccounts.size(); ++i) {
        if (m_appAccounts.at(i).id == m_accountId) {
            QVariantMap out = accountRow(m_appAccounts.at(i), i + 1);
            out.insert(QStringLiteral("appName"), m_appToolkit.name);
            out.insert(QStringLiteral("logoUrl"), logoUrl(m_appToolkit.slug, m_appToolkit.logo));
            return out;
        }
    }
    return QVariantMap{{QStringLiteral("gone"), true}, {QStringLiteral("number"), 0},
                       {QStringLiteral("title"), QString()}, {QStringLiteral("id"), m_accountId}};
}

void ConnectAppsPage::openAccount(const QString &id) {
    if (!m_appOpen || id.isEmpty())
        return;
    m_accountId = id;
    m_accountNotice.clear();
    m_disconnecting = false;
    m_view = QStringLiteral("account");
    emit changed();
    for (const ConnectApps::Account &account : m_appAccounts) {
        if (account.id == id) {
            loadIdentities(m_appToolkit.slug, {account});
            break;
        }
    }
}

QString ConnectAppsPage::aliasSuggestionFor(const QString &accountId) const {
    for (const ConnectApps::Account &account : m_appAccounts) {
        if (account.id != accountId)
            continue;
        if (!account.alias.isEmpty())
            return account.alias;
        QStringList taken;
        for (const ConnectApps::Account &other : m_appAccounts)
            if (other.id != accountId && !other.alias.isEmpty())
                taken << other.alias;
        const ConnectApps::Identity identity = m_identities.value(account.id);
        return ConnectApps::aliasSuggestion(identity.email, taken);
    }
    return {};
}

void ConnectAppsPage::renameAccount(const QString &accountId, const QString &typed) {
    if (m_accountBusy || accountId.isEmpty())
        return;
    const QString alias = ConnectApps::normalizedAlias(typed);
    if (alias.isEmpty()) {
        setAccountNotice(tr("Use letters or numbers in the name."));
        return;
    }
    const QString appName = m_appToolkit.name;
    for (const ConnectApps::Account &account : m_appAccounts) {
        if (account.id != accountId && account.alias == alias) {
            setAccountNotice(tr("You already have a %1 account named “%2”.").arg(appName, ConnectApps::shownAlias(alias)));
            return;
        }
    }
    m_accountNotice.clear();
    m_accountBusy = true;
    m_busyAccountId = accountId;
    emit changed();
    m_composio->rename(accountId, alias, [this, accountId, alias](const ConnectApps::Error &error, const QJsonValue &) {
        m_accountBusy = false;
        m_busyAccountId.clear();
        if (!error.isEmpty()) {
            m_accountNotice = tr("Couldn’t save the name: %1").arg(error.message);
            emit changed();
            return;
        }
        for (ConnectApps::Account &account : m_appAccounts)
            if (account.id == accountId)
                account.alias = alias;
        m_accountNotice.clear();
        emit changed();
        loadAppAccounts();
    });
}

void ConnectAppsPage::disconnectAccount(const QString &accountId) {
    if (m_disconnecting)
        return;
    QString id = accountId;
    if (id.isEmpty() && !m_accountId.isEmpty())
        id = m_accountId;
    if (id.isEmpty())
        return;
    m_disconnecting = true;
    m_accountBusy = true;
    m_busyAccountId = id;
    m_accountNotice.clear();
    emit changed();
    m_composio->disconnect(id, [this](const ConnectApps::Error &error, const QJsonValue &) {
        m_disconnecting = false;
        m_accountBusy = false;
        m_busyAccountId.clear();
        if (!error.isEmpty()) {
            m_accountNotice = tr("Couldn’t disconnect: %1").arg(error.message);
            emit changed();
            return;
        }
        m_accountNotice.clear();
        if (m_view == QLatin1String("account")) {
            m_view = QStringLiteral("app");
            m_accountId.clear();
        }
        emit changed();
        refreshApp();
        loadHome();
    });
}

void ConnectAppsPage::tryIt(const QString &prompt) {
    const QVariantList on = onBots();
    if (on.isEmpty())
        return;
    const QString profile = on.first().toMap().value(QStringLiteral("profile")).toString();
    if (profile.isEmpty())
        return;
    emit openChatRequested(profile, prompt);
}

// ---- Connecting to an app (HQ's §10.8 connect flow)

QString ConnectAppsPage::connectLabel() const {
    if (m_connectPhase == QLatin1String("preparing"))
        return tr("Getting Ready…");
    if (m_connectPhase == QLatin1String("link"))
        return tr("Opening…");
    if (m_connectPhase == QLatin1String("sign-in"))
        return tr("Signing in…");
    if (m_connectPhase == QLatin1String("checking"))
        return tr("Checking…");
    return QString();
}

void ConnectAppsPage::setConnectingPhase(const QString &phase) {
    if (m_connectPhase == phase)
        return;
    m_connectPhase = phase;
    emit changed();
}

void ConnectAppsPage::beginAuthCallback() {
    closeCallbackServer();
    if (!m_callbackServer)
        m_callbackServer = new QTcpServer(this);
    m_callbackServer->listen(QHostAddress::LocalHost, 0);
}

void ConnectAppsPage::closeCallbackServer() {
    if (m_callbackServer && m_callbackServer->isListening())
        m_callbackServer->close();
}

void ConnectAppsPage::onAuthConnection() {
    if (!m_callbackServer)
        return;
    int connections = 0;
    while (QTcpSocket *socket = m_callbackServer->nextPendingConnection()) {
        if (++connections > 8 || m_connectPhase != QLatin1String("sign-in")) {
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
            if (target.path() != QLatin1String("/composio/callback"))
                return;
            onCallbackQuery(target);
        });
    }
}

void ConnectAppsPage::onCallbackQuery(const QUrl &target) {
    if (m_run.generation != m_connectGeneration || m_run.cancelled)
        return;
    if (m_connectPhase != QLatin1String("sign-in") && m_connectPhase != QLatin1String("checking"))
        return;
    const QUrlQuery query(target);
    const QString status = query.queryItemValue(QStringLiteral("status"), QUrl::FullyDecoded).trimmed().toLower();
    QString id = query.queryItemValue(QStringLiteral("connected_account_id"), QUrl::FullyDecoded).trimmed();
    if (id.isEmpty())
        id = m_run.accountId;
    if (id.isEmpty()) {
        connectRunFailed(tr("Composio lost this sign-in. Try again."));
        return;
    }
    m_run.accountId = id;
    m_run.callbackSeen = true;
    if (status == QLatin1String("failed") || status == QLatin1String("error"))
        m_run.declinedStatus = status;
    else
        m_run.declinedStatus.clear();
    setConnectingPhase(QStringLiteral("checking"));
    m_connectTimer.stop();
    m_connectTimer.start(qMax(1, m_callbackWaitMs));
    m_connectPoll.setInterval(qMax(10, m_pollMs));
    m_connectPoll.start();
    pollConnectAccount();
}

void ConnectAppsPage::connectRunFailed(const QString &message) {
    m_connectPoll.stop();
    m_connectTimer.stop();
    closeCallbackServer();
    m_connectPhase = QStringLiteral("idle");
    m_connectOutcomeKind = QStringLiteral("failed");
    m_connectOutcome = message;
    emit changed();
}

void ConnectAppsPage::finishConnectRun() {
    m_connectPoll.stop();
    m_connectTimer.stop();
    closeCallbackServer();
    m_connectPhase = QStringLiteral("idle");
    emit changed();
}

void ConnectAppsPage::connectApp() {
    if (m_connectPhase != QLatin1String("idle") && !m_connectPhase.isEmpty())
        return;
    if (!m_session.valid() || !m_appOpen || m_appToolkit.slug.isEmpty())
        return;
    m_connectAdding = false;
    m_accountNotice.clear();
    const int gen = ++m_connectGeneration;
    m_run = {};
    m_run.generation = gen;
    m_run.slug = m_appToolkit.slug;
    m_run.appName = m_appToolkit.name;
    m_connectOutcomeKind.clear();
    m_connectOutcome.clear();
    m_connectPhase = QStringLiteral("link");
    emit changed();
    auto proceed = [this, gen](const ConnectApps::Session &useSession) {
        if (gen != m_connectGeneration || m_run.cancelled)
            return;
        const QString sessionId = useSession.id;
        beginAuthCallback();
        if (!m_callbackServer || !m_callbackServer->isListening()) {
            connectRunFailed(tr("Couldn’t open the sign-in sheet. Try again."));
            return;
        }
        const QString callback = QStringLiteral("http://127.0.0.1:%1/composio/callback").arg(m_callbackServer->serverPort());
        auto handle = QSharedPointer<std::function<void(const ConnectApps::Error &, const QJsonValue &, bool)>>::create();
        *handle = [this, handle, gen, sessionId, callback](const ConnectApps::Error &error, const QJsonValue &body, bool retried) {
            if (gen != m_connectGeneration || m_run.cancelled)
                return;
            if (!error.isEmpty()) {
                if (!retried && error.kind == QLatin1String("rejected")
                        && error.message.contains(QStringLiteral("callback"), Qt::CaseInsensitive)) {
                    m_composio->link(sessionId, m_run.slug, m_run.alias, QString(),
                                     [handle](const ConnectApps::Error &e, const QJsonValue &b) { (*handle)(e, b, true); });
                    return;
                }
                closeCallbackServer();
                m_connectPoll.stop();
                m_connectTimer.stop();
                if (ConnectApps::isOwnAppRefusal(error)) {
                    m_connectPhase = QStringLiteral("idle");
                    m_connectOutcomeKind = QStringLiteral("needsOwnApp");
                    m_connectOutcome.clear();
                    emit changed();
                } else {
                    connectRunFailed(error.message);
                }
                return;
            }
            const QJsonObject obj = body.toObject();
            const QString raw = obj.value(QStringLiteral("redirect_url")).toString().trimmed();
            const QUrl url = ConnectApps::safeConnectLink(raw, m_base);
            if (!url.isValid() || url.isEmpty()) {
                connectRunFailed(ConnectApps::Error::problem().message);
                return;
            }
            m_run.accountId = obj.value(QStringLiteral("connected_account_id")).toString();
            m_run.linkUrl = url;
            const QString label = m_run.alias.isEmpty() ? m_appToolkit.name : m_run.alias;
            Q_UNUSED(label);
            m_connectPhase = QStringLiteral("sign-in");
            emit changed();
            const bool opened = m_browserOpener ? m_browserOpener(url) : QDesktopServices::openUrl(url);
            if (!opened) {
                connectRunFailed(tr("Couldn’t open the sign-in sheet. Try again."));
                return;
            }
            m_connectTimer.start(qMax(1, m_callbackWaitMs));
        };
        m_composio->link(sessionId, m_run.slug, m_run.alias, callback,
                         [handle](const ConnectApps::Error &e, const QJsonValue &b) { (*handle)(e, b, false); });
    };
    proceed(m_session);
}

void ConnectAppsPage::pollConnectAccount() {
    if (m_connectPhase != QLatin1String("checking") || m_run.cancelled)
        return;
    if (m_run.accountId.isEmpty()) {
        connectRunFailed(tr("Composio lost this sign-in. Try again."));
        return;
    }
    const int gen = m_connectGeneration;
    const QString accountId = m_run.accountId;
    m_composio->account(accountId, [this, gen, accountId](const ConnectApps::Error &error, const QJsonValue &body) {
        if (gen != m_connectGeneration || m_connectPhase != QLatin1String("checking") || m_run.cancelled)
            return;
        const bool declined = m_run.declinedStatus == QLatin1String("failed") || m_run.declinedStatus == QLatin1String("error");
        if (!error.isEmpty()) {
            if (error.kind == QLatin1String("notFound")) {
                connectRunFailed(declined ? tr("The sign-in was declined.") : tr("Composio lost this sign-in. Try again."));
            } else {
                ++m_run.pollFailures;
            }
            return;
        }
        const ConnectApps::Account account = ConnectApps::readAccount(body);
        if (account.id.isEmpty()) {
            connectRunFailed(tr("Composio lost this sign-in. Try again."));
            return;
        }
        if (account.isActive()) {
            m_connectOutcomeKind = QStringLiteral("connected");
            m_connectOutcome.clear();
            m_connectAdding = false;
            finishConnectRun();
            refreshApp();
            loadHome();
            return;
        }
        if (declined) {
            connectRunFailed(account.reason.isEmpty() ? tr("The sign-in was declined.") : account.reason);
            return;
        }
        if (account.status == QLatin1String("FAILED") || account.status == QLatin1String("EXPIRED")) {
            connectRunFailed(account.reason.isEmpty() ? tr("The sign-in didn’t finish. Try again.") : account.reason);
            return;
        }
    });
}

void ConnectAppsPage::cancelConnect() {
    if (m_connectPhase.isEmpty() || m_connectPhase == QLatin1String("idle"))
        return;
    ++m_connectGeneration;
    m_run.cancelled = true;
    m_connectPoll.stop();
    m_connectTimer.stop();
    closeCallbackServer();
    m_connectPhase = QStringLiteral("idle");
    m_connectOutcomeKind = QStringLiteral("unfinished");
    m_connectOutcome.clear();
    emit changed();
}

void ConnectAppsPage::ensureMultiAccountSession(std::function<void(const QString &error, const ConnectApps::Session &session)> done) {
    if (!m_session.valid()) {
        done(ConnectApps::Error::problem().message, {});
        return;
    }
    if (ConnectApps::isMultiAccount(m_session, knownMultiAccount())) {
        done(QString(), m_session);
        return;
    }
    m_moving = true;
    const int gen = m_connectGeneration;
    fetchRecord([this, gen, done](bool ok, const ConnectApps::Record &record) {
        if (gen != m_connectGeneration) {
            m_moving = false;
            return;
        }
        if (!ok) {
            m_moving = false;
            done(tr("Couldn’t read this gateway’s Connect Apps setting."), {});
            return;
        }
        if (record.valid())
            m_record = record;
        const ConnectApps::Session current = m_session;
        const QString user = record.valid() ? record.userId
                : (!current.userId.isEmpty() ? current.userId : cachedUserId());
        if (user.isEmpty()) {
            m_moving = false;
            done(ConnectApps::Error::problem().message, {});
            return;
        }
        // Move every bot (hidden ones too) whose composio server names another session.
        const QList<BotModel::Bot> allBots = m_bots ? m_bots->bots() : QList<BotModel::Bot>();
        QStringList profiles;
        for (const BotModel::Bot &bot : allBots)
            profiles << bot.profile;
        auto servers = QSharedPointer<QList<QPair<QString, QString>>>::create();
        auto readError = QSharedPointer<QString>::create();
        runBatched<QString>(profiles, 3, [this, servers, readError](const QString &profile, std::function<void()> next) {
            m_client->call(QStringLiteral("mcp.servers.list"), QJsonObject{{QStringLiteral("profile"), profile}},
                           [servers, readError, profile, next](const QJsonValue &result, const QJsonObject &error) {
                if (!error.isEmpty()) {
                    if (readError->isEmpty())
                        *readError = error.value(QStringLiteral("message")).toString().trimmed();
                    next();
                    return;
                }
                for (const QJsonValue &value : result.toObject().value(QStringLiteral("servers")).toArray()) {
                    const QJsonObject row = value.toObject();
                    if (row.value(QStringLiteral("name")).toString() == ConnectApps::ServerName)
                        servers->append({profile, row.value(QStringLiteral("url")).toString()});
                }
                next();
            });
        }, [this, gen, user, servers, readError, done] {
            if (gen != m_connectGeneration) {
                m_moving = false;
                return;
            }
            if (!readError->isEmpty()) {
                m_moving = false;
                done(*readError, {});
                return;
            }
            auto getOrCreate = [this, gen, user, servers, done](std::function<void(const ConnectApps::Session &)> got) {
                auto useNext = [this, gen, user, servers, done, got](const ConnectApps::Session &next) {
                    const bool hadRecord = m_record.valid();
                    QStringList pending;
                    for (const auto &pair : *servers)
                        if (ConnectApps::sessionIdFromMcpUrl(pair.second) != next.id)
                            pending << pair.first;
                    QString key;
                    if (m_secrets) {
                        const std::optional<QString> stored = m_secrets->lookup(ConnectApps::KeyName);
                        if (stored)
                            key = *stored;
                    }
                    if (!pending.isEmpty() && key.isEmpty()) {
                        m_moving = false;
                        done(tr("Add your Composio API key first."), {});
                        return;
                    }
                    auto failures = QSharedPointer<QStringList>::create();
                    runBatched<QString>(pending, 3, [this, key, next, failures](const QString &profile, std::function<void()> step) {
                        turnOn(profile, key, next.mcpUrl, [failures, step](const QString &error) {
                            if (!error.isEmpty())
                                failures->append(error);
                            step();
                        });
                    }, [this, gen, user, next, servers, failures, hadRecord, done, got] {
                        if (gen != m_connectGeneration) {
                            m_moving = false;
                            return;
                        }
                        if (!failures->isEmpty()) {
                            const QString reason = failures->first();
                            const int count = int(failures->size());
                            m_moving = false;
                            done(count == 1 ? tr("1 bot couldn’t be updated (%1). Try again.").arg(reason)
                                            : tr("%1 bots couldn’t be updated (%2). Try again.").arg(count).arg(reason), {});
                            return;
                        }
                        Q_UNUSED(servers);
                        auto finishWrite = [this, user, next, done](const QString &error) {
                            if (!error.isEmpty()) {
                                m_moving = false;
                                done(error, {});
                                return;
                            }
                            m_session = next;
                            cacheSession(user, next.id);
                            saveScoped(QStringLiteral("moving"), QJsonValue::Null);
                            m_moving = false;
                            updateReconcilePoll();
                            emit changed();
                            loadBots();
                            done(QString(), next);
                        };
                        if (hadRecord || !servers->isEmpty()) {
                            ConnectApps::Record fresh = m_record.valid() ? m_record : ConnectApps::Record{user, next.id, false};
                            fresh.userId = user;
                            fresh.sessionId = next.id;
                            writeRecord(fresh, [this, fresh, finishWrite](const QString &error) {
                                if (error.isEmpty()) {
                                    m_record = fresh;
                                    m_recordLoaded = true;
                                }
                                finishWrite(error);
                            });
                        } else {
                            finishWrite(QString());
                        }
                    });
                };
                const QJsonObject moving = m_saved.value(QStringLiteral("moving")).toObject().value(scopeKey()).toObject();
                const QString movingUser = moving.value(QStringLiteral("userId")).toString();
                const QString movingId = moving.value(QStringLiteral("sessionId")).toString();
                if (movingUser == user && !movingId.isEmpty()) {
                    m_composio->readSession(movingId, [this, gen, user, done, useNext](const ConnectApps::Error &error, const QJsonValue &body) {
                        if (gen != m_connectGeneration)
                            return;
                        if (error.isEmpty()) {
                            const ConnectApps::Session kept = ConnectApps::readSession(body);
                            if (kept.valid() && ConnectApps::isMultiAccount(kept, knownMultiAccount())) {
                                useNext(kept);
                                return;
                            }
                        }
                        m_composio->createSession(user, [this, gen, user, useNext, done](const ConnectApps::Error &madeError, const QJsonValue &madeBody) {
                            if (gen != m_connectGeneration) {
                                m_moving = false;
                                return;
                            }
                            if (!madeError.isEmpty()) {
                                m_moving = false;
                                done(madeError.message, {});
                                return;
                            }
                            const ConnectApps::Session made = ConnectApps::readSession(madeBody);
                            if (!made.valid()) {
                                m_moving = false;
                                done(ConnectApps::Error::problem().message, {});
                                return;
                            }
                            noteMultiAccount(made);
                            if (!ConnectApps::isMultiAccount(made, knownMultiAccount())) {
                                m_moving = false;
                                done(tr("Composio didn’t allow more than one account per app."), {});
                                return;
                            }
                            saveScoped(QStringLiteral("moving"), QJsonObject{{QStringLiteral("userId"), user},
                                                                            {QStringLiteral("sessionId"), made.id}});
                            useNext(made);
                        });
                    });
                    return;
                }
                m_composio->createSession(user, [this, gen, user, useNext, done](const ConnectApps::Error &madeError, const QJsonValue &madeBody) {
                    if (gen != m_connectGeneration) {
                        m_moving = false;
                        return;
                    }
                    if (!madeError.isEmpty()) {
                        m_moving = false;
                        done(madeError.message, {});
                        return;
                    }
                    const ConnectApps::Session made = ConnectApps::readSession(madeBody);
                    if (!made.valid()) {
                        m_moving = false;
                        done(ConnectApps::Error::problem().message, {});
                        return;
                    }
                    noteMultiAccount(made);
                    if (!ConnectApps::isMultiAccount(made, knownMultiAccount())) {
                        m_moving = false;
                        done(tr("Composio didn’t allow more than one account per app."), {});
                        return;
                    }
                    saveScoped(QStringLiteral("moving"), QJsonObject{{QStringLiteral("userId"), user},
                                                                    {QStringLiteral("sessionId"), made.id}});
                    useNext(made);
                });
            };
            getOrCreate([](const ConnectApps::Session &) {});
        });
    });
}

void ConnectAppsPage::addAnotherAccount(const QString &typed) {
    if (m_connectPhase != QLatin1String("idle") && !m_connectPhase.isEmpty())
        return;
    if (!m_appOpen || !m_appToolkit.connected())
        return;
    const QString alias = ConnectApps::normalizedAlias(typed);
    if (alias.isEmpty()) {
        setAccountNotice(tr("Use letters or numbers in the name."));
        return;
    }
    for (const ConnectApps::Account &account : m_appAccounts) {
        if (account.alias == alias) {
            setAccountNotice(tr("You already have a %1 account named “%2”.")
                                 .arg(m_appToolkit.name, ConnectApps::shownAlias(alias)));
            return;
        }
    }
    m_accountNotice.clear();
    m_connectAdding = true;
    const int gen = ++m_connectGeneration;
    m_run = {};
    m_run.generation = gen;
    m_run.slug = m_appToolkit.slug;
    m_run.appName = m_appToolkit.name;
    m_run.alias = alias;
    m_run.adding = true;
    m_connectOutcomeKind.clear();
    m_connectOutcome.clear();
    m_connectPhase = QStringLiteral("preparing");
    emit changed();
    ensureMultiAccountSession([this, gen](const QString &error, const ConnectApps::Session &session) {
        if (gen != m_connectGeneration || m_run.cancelled)
            return;
        if (!error.isEmpty()) {
            connectRunFailed(error);
            return;
        }
        m_connectPhase = QStringLiteral("link");
        emit changed();
        beginAuthCallback();
        if (!m_callbackServer || !m_callbackServer->isListening()) {
            connectRunFailed(tr("Couldn’t open the sign-in sheet. Try again."));
            return;
        }
        const QString callback = QStringLiteral("http://127.0.0.1:%1/composio/callback").arg(m_callbackServer->serverPort());
        auto handle = QSharedPointer<std::function<void(const ConnectApps::Error &, const QJsonValue &, bool)>>::create();
        *handle = [this, handle, gen, session, callback](const ConnectApps::Error &err, const QJsonValue &body, bool retried) {
            if (gen != m_connectGeneration || m_run.cancelled)
                return;
            if (!err.isEmpty()) {
                if (!retried && err.kind == QLatin1String("rejected")
                        && err.message.contains(QStringLiteral("callback"), Qt::CaseInsensitive)) {
                    m_composio->link(session.id, m_run.slug, m_run.alias, QString(),
                                     [handle](const ConnectApps::Error &e, const QJsonValue &b) { (*handle)(e, b, true); });
                    return;
                }
                closeCallbackServer();
                m_connectPoll.stop();
                m_connectTimer.stop();
                if (ConnectApps::isOwnAppRefusal(err)) {
                    m_connectPhase = QStringLiteral("idle");
                    m_connectOutcomeKind = QStringLiteral("needsOwnApp");
                    m_connectOutcome.clear();
                    emit changed();
                } else {
                    connectRunFailed(err.message);
                }
                return;
            }
            const QJsonObject obj = body.toObject();
            const QUrl url = ConnectApps::safeConnectLink(obj.value(QStringLiteral("redirect_url")).toString().trimmed(), m_base);
            if (!url.isValid() || url.isEmpty()) {
                connectRunFailed(ConnectApps::Error::problem().message);
                return;
            }
            m_run.accountId = obj.value(QStringLiteral("connected_account_id")).toString();
            m_run.linkUrl = url;
            m_connectPhase = QStringLiteral("sign-in");
            emit changed();
            const bool opened = m_browserOpener ? m_browserOpener(url) : QDesktopServices::openUrl(url);
            if (!opened) {
                connectRunFailed(tr("Couldn’t open the sign-in sheet. Try again."));
                return;
            }
            m_connectTimer.start(qMax(1, m_callbackWaitMs));
        };
        m_composio->link(session.id, m_run.slug, m_run.alias, callback,
                         [handle](const ConnectApps::Error &e, const QJsonValue &b) { (*handle)(e, b, false); });
    });
}

// ---- Remove Composio

void ConnectAppsPage::removeComposio() {
    if (m_removing)
        return;
    m_removing = true;
    m_removingLabel = tr("Removing…");
    m_reconcileTimer.stop();
    m_reconcilePoll.stop();
    m_reconciling = false;
    emit changed();
    auto finish = [this](const QString &gatewayReason) {
        if (m_secrets)
            m_secrets->remove(ConnectApps::KeyName);
        m_keySaved = false;
        m_keyHint.clear();
        saveScoped(QStringLiteral("sessions"), QJsonValue::Null);
        saveScoped(QStringLiteral("verified"), QJsonValue::Null);
        saveScoped(QStringLiteral("multi"), QJsonValue::Null);
        saveScoped(QStringLiteral("moving"), QJsonValue::Null);
        saveScoped(QStringLiteral("identities"), QJsonValue::Null);
        m_cachedUserId.clear();
        m_cachedSessionId.clear();
        m_identities.clear();
        m_identityAsked.clear();
        m_session = {};
        m_record = {};
        m_recordLoaded = false;
        resetTransient();
        m_phase = QStringLiteral("setup");
        m_view = QStringLiteral("home");
        m_removing = false;
        m_removingLabel.clear();
        m_reconcileTry = 0;
        if (!gatewayReason.isEmpty()) {
            m_setupNoticeTitle = tr("Removed From This Computer Only");
            m_setupNoticeText = tr("Lookout couldn’t update every bot (%1). If Capabilities › Connectors still lists “composio” on a bot, remove it there.")
                                    .arg(gatewayReason);
            m_setupNoticeError = false;
        } else {
            m_setupNoticeTitle.clear();
            m_setupNoticeText.clear();
            m_setupNoticeError = false;
        }
        updateReconcilePoll();
        emit changed();
    };
    if (!m_client || m_client->status() != GatewayClient::Status::Connected) {
        finish(tr("this gateway isn’t connected"));
        return;
    }
    QStringList profiles;
    QSet<QString> seen;
    const QList<BotModel::Bot> allBots = m_bots ? m_bots->bots() : QList<BotModel::Bot>();
    for (const BotModel::Bot &bot : allBots) {
        if (!seen.contains(bot.profile)) {
            seen.insert(bot.profile);
            profiles << bot.profile;
        }
    }
    auto failures = QSharedPointer<QStringList>::create();
    runBatched<QString>(profiles, 3, [this, failures](const QString &profile, std::function<void()> next) {
        turnOff(profile, [failures, next](const QString &error) {
            if (!error.isEmpty())
                failures->append(error);
            next();
        });
    }, [this, failures, finish] {
        QString reason = failures->isEmpty() ? QString() : failures->first();
        clearRecord([this, failures, reason, finish](const QString &recordError) mutable {
            if (reason.isEmpty())
                reason = recordError;
            finish(reason);
        });
    });
}

void ConnectAppsPage::openComposio() {
    const QUrl url(ConnectApps::dashboardUrl());
    if (m_browserOpener)
        m_browserOpener(url);
    else
        QDesktopServices::openUrl(url);
}
