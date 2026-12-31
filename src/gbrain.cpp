// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "gbrain.h"

#include "gatewayclient.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSet>
#include <QUrl>
#include <QUrlQuery>

namespace {
struct Words {
    Q_DECLARE_TR_FUNCTIONS(GBrain)
};
QString field(const QJsonValue &v, int max) { return v.toString().trimmed().left(max); }
} // namespace

namespace GBrain {

bool validSlug(const QString &slug) {
    static const QRegularExpression part(QStringLiteral("^[\\p{L}\\p{N}\\p{M}_][\\p{L}\\p{N}\\p{M}_.-]*$"));
    if (slug.isEmpty() || slug.size() > 255)
        return false;
    for (const QString &p : slug.split(QRegularExpression(QStringLiteral("[:/]"))))
        if (!part.match(p).hasMatch())
            return false;
    return true;
}

bool validSource(const QString &id) {
    static const QRegularExpression re(QStringLiteral("^[a-z0-9](?:[a-z0-9-]{0,30}[a-z0-9])?$"));
    return re.match(id).hasMatch();
}

bool validFactId(const QString &id) {
    static const QRegularExpression re(QStringLiteral("^[1-9]\\d{0,15}$"));
    return re.match(id).hasMatch();
}

QVariantMap status(const QJsonObject &r) {
    const bool ready = r.value("installed").toBool() && r.value("ready").toBool();
    const QJsonObject settings = r.value("settings").toObject();
    const QJsonValue count = r.value("stats").toObject().value("total_pages");
    const bool canSave = ready && r.value("supports_private_facts").toBool();
    QVariantMap out{{"ready", ready}, {"enabled", settings.value("enabled").toBool()},
                    {"autoRecall", settings.value("auto_recall").toBool()}, {"canSave", canSave},
                    {"canCorrect", canSave && r.value("supports_fact_corrections").toBool()},
                    {"canAsk", ready && r.value("supports_ask").toBool()}};
    if (r.value("installed").isBool())
        out.insert("installed", r.value("installed").toBool());
    if (count.isDouble() && count.toDouble() >= 0)
        out.insert("count", qint64(count.toDouble()));
    if (!ready)
        out.insert("error", r.value("installed") == QJsonValue(false)
                                ? Words::tr("Install GBrain on the computer running Hermes, then check again.")
                                : Words::tr("Hermes could not read the GBrain database. Check initialization and access on the host."));
    return out;
}

QVariantList pages(const QJsonValue &rows, bool bot) {
    QVariantList out;
    for (const QJsonValue &v : rows.toArray()) {
        if (out.size() == 100)
            break;
        const QJsonObject r = v.toObject();
        const QString slug = r.value("slug").toString(), source = r.value("source_id").toString();
        if (!validSlug(slug) || (!source.isEmpty() && !validSource(source)))
            continue;
        if (bot && (r.value("visibility").toString() == u"private" || !r.value("readable_by").isUndefined()
                    || r.value("result_type").toString() == u"fact" || !r.value("fact_id").isUndefined()))
            continue;
        out << QVariantMap{{"slug", slug}, {"sourceId", source}, {"title", field(r.value("title"), 300).isEmpty() ? slug : field(r.value("title"), 300)},
                           {"text", field(r.value("snippet"), 600)}, {"type", field(r.value("type"), 80)},
                           {"date", field(r.value("updated_at"), 48)}};
    }
    return out;
}

QVariantList facts(const QJsonValue &rows, bool bot) {
    QVariantList out;
    for (const QJsonValue &v : rows.toArray()) {
        if (out.size() == 100)
            break;
        const QJsonObject r = v.toObject();
        const QString text = field(r.value("fact"), 2000);
        if (text.isEmpty() || (bot && r.value("visibility").toString() != u"world"))
            continue;
        const QJsonValue id = r.value("id");
        out << QVariantMap{{"id", id.isDouble() ? QString::number(qint64(id.toDouble())) : id.toString()}, {"text", text},
                           {"title", field(r.value("entity"), 160)}, {"type", field(r.value("kind"), 60)},
                           {"sourceId", r.value("source_id").toString()}, {"visibility", r.value("visibility").toString()},
                           {"provenance", field(r.value("provenance"), 300)}, {"date", field(r.value("created_at"), 48)}};
    }
    return out;
}

QString question(const QString &text, const QString &draft) {
    return (draft.isEmpty() ? QString() : draft + QStringLiteral("\n\n")) + QStringLiteral("Ask GBrain · ") + text.trimmed()
           + QStringLiteral("\nPlease link the GBrain sources you used.");
}

QVariantMap citation(const QString &href) {
    static const QRegularExpression re(QStringLiteral("^#gbrain/([^?#]+)(?:\\?source_id=([^?#]+))?$"));
    if (href.size() > 3200)
        return {};
    const QRegularExpressionMatch m = re.match(href);
    if (!m.hasMatch() || (m.hasCaptured(2) && !validSource(m.captured(2))))
        return {};
    const QString slug = QUrl::fromPercentEncoding(m.captured(1).toUtf8());
    if (!validSlug(slug))
        return {};
    return {{"slug", slug}, {"sourceId", m.captured(2)}};
}

} // namespace GBrain

GBrainPage::GBrainPage(GatewayClient *client, QObject *parent) : QObject(parent), m_client(client) {}

QString GBrainPage::path(const QString &rest) const { return QStringLiteral("/api/plugins/") + GBrain::Plugin + rest; }

QUrlQuery GBrainPage::query() const {
    QUrlQuery q;
    if (!m_profile.isEmpty())
        q.addQueryItem(QStringLiteral("profile"), m_profile);
    return q;
}

void GBrainPage::setProfile(const QString &profile) {
    const QString bot = profile.isEmpty() ? QStringLiteral("default") : profile;
    if (bot == m_profile)
        return;
    reset();
    m_profile = bot;
}

void GBrainPage::prepare(const QString &profile) {
    setProfile(profile);
    if (m_client && !m_loading)
        readStatus(false);
}

void GBrainPage::show(const QString &profile) {
    setProfile(profile);
    m_fromChat = false;
    if (!m_shown) {
        m_shown = true;
        emit shownChanged();
    }
    refresh();
}

void GBrainPage::hide() {
    if (!m_shown)
        return;
    m_shown = false;
    emit shownChanged();
}

void GBrainPage::reset() {
    ++m_generation;
    m_status.clear();
    m_results.clear();
    m_facts.clear();
    m_page.clear();
    m_error.clear();
    m_warning.clear();
    m_notice.clear();
    m_search.clear();
    m_scope = QStringLiteral("pages");
    m_loading = false;
    m_fromChat = false;
    m_sources.clear();
    emit changed();
    emit sourcesChanged();
}

void GBrainPage::fail(int status, const QByteArray &body, int generation) {
    if (generation != m_generation)
        return;
    m_loading = false;
    if (status == 404) {
        m_status = {{"installed", false}, {"ready", false}};
        m_error = Words::tr("Set up GBrain for this bot.");
    } else {
        const QString said = QJsonDocument::fromJson(body).object().value("detail").toString().trimmed().left(300);
        m_error = said.isEmpty() ? Words::tr("GBrain could not complete this request. Check the host and try again.") : said;
    }
    emit changed();
}

void GBrainPage::refresh() {
    if (m_client)
        readStatus(true);
}

void GBrainPage::readStatus(bool andList) {
    const int generation = ++m_generation;
    m_loading = true;
    m_error.clear();
    emit changed();
    // Only the add-on's own status route says it is set up.
    m_client->get(path(QStringLiteral("/status")), query(), [this, generation, andList](int code, const QByteArray &body) {
        if (generation != m_generation)
            return;
        if (code != 200)
            return fail(code, body, generation);
        m_status = GBrain::status(QJsonDocument::fromJson(body).object());
        if (!m_status.value("ready").toBool() || !andList) {
            m_loading = false;
            m_error = m_status.value("error").toString();
            emit changed();
            return;
        }
        if (!m_status.value("enabled").toBool()) {
            m_loading = false;
            m_error = Words::tr("GBrain reads are turned off for this bot.");
            emit changed();
            return;
        }
        read();
    });
}

void GBrainPage::read() {
    const int generation = m_generation;
    const bool factsScope = m_scope == u"facts";
    QUrlQuery q = query();
    q.addQueryItem(QStringLiteral("limit"), QStringLiteral("30"));
    QString rest = factsScope ? QStringLiteral("/facts") : QStringLiteral("/pages");
    if (!m_search.isEmpty()) {
        q.addQueryItem(QStringLiteral("q"), m_search);
        if (!factsScope) {
            rest = QStringLiteral("/search");
            q.addQueryItem(QStringLiteral("mode"), QStringLiteral("keyword"));
        }
    }
    m_loading = true;
    emit changed();
    m_client->get(path(rest), q, [this, generation, factsScope, rest](int code, const QByteArray &body) {
        if (generation != m_generation)
            return;
        if (code != 200)
            return fail(code, body, generation);
        const QJsonObject data = QJsonDocument::fromJson(body).object();
        const QJsonValue list = factsScope ? data.value("facts") : rest == u"/search" ? data.value("results") : data.value("pages");
        m_loading = false;
        if (!data.value("ok").toBool() || !list.isArray()) {
            m_error = Words::tr("GBrain returned an incomplete result. Check the add-on's version.");
            emit changed();
            return;
        }
        m_results = factsScope ? QVariantList() : GBrain::pages(list);
        m_facts = factsScope ? GBrain::facts(list) : GBrain::facts(data.value("facts"));
        m_warning = data.value("warnings").toArray().isEmpty() ? QString() : Words::tr("Some GBrain sources were unavailable.");
        emit changed();
    });
}

void GBrainPage::setScope(const QString &scope) {
    const QString next = scope == u"facts" ? QStringLiteral("facts") : QStringLiteral("pages");
    if (next == m_scope)
        return;
    m_scope = next;
    m_results.clear();
    m_facts.clear();
    ++m_generation;
    emit changed();
    if (m_status.value("ready").toBool())
        read();
}

void GBrainPage::setSearch(const QString &words) {
    QString w = words.trimmed().left(1000);
    if (w.startsWith(u'-'))
        w = w.mid(1).trimmed(); // the add-on refuses a leading dash
    if (w == m_search)
        return;
    m_search = w;
    ++m_generation;
    emit changed();
    if (m_status.value("ready").toBool())
        read();
}

void GBrainPage::openPage(const QString &slug, const QString &sourceId) {
    if (!GBrain::validSlug(slug) || (!sourceId.isEmpty() && !GBrain::validSource(sourceId)))
        return;
    const int generation = ++m_generation;
    QUrlQuery q = query();
    if (!sourceId.isEmpty())
        q.addQueryItem(QStringLiteral("source_id"), sourceId);
    QStringList parts;
    for (const QString &p : slug.split(u'/'))
        parts << QString::fromLatin1(QUrl::toPercentEncoding(p));
    m_page = {{"slug", slug}, {"sourceId", sourceId}, {"loading", true}};
    emit changed();
    m_client->get(path(QStringLiteral("/pages/") + parts.join(u'/')), q, [this, generation, slug, sourceId](int code, const QByteArray &body) {
        if (generation != m_generation)
            return;
        if (code != 200) {
            m_page.clear();
            return fail(code, body, generation);
        }
        const QJsonObject data = QJsonDocument::fromJson(body).object();
        const QVariantList found = GBrain::pages(QJsonArray{data});
        const QVariantMap page = found.isEmpty() ? QVariantMap() : found.first().toMap();
        if (!data.value("ok").toBool() || page.value("slug").toString() != slug
            || (!sourceId.isEmpty() && !page.value("sourceId").toString().isEmpty() && page.value("sourceId").toString() != sourceId)) {
            m_page.clear();
            m_error = Words::tr("GBrain could not check this page. Search again.");
            emit changed();
            return;
        }
        QStringList text;
        for (const QString &part : {data.value("compiled_truth").toString(), data.value("content").toString()})
            if (!part.trimmed().isEmpty() && !text.contains(part.trimmed()))
                text << part.trimmed().left(512000);
        QVariantList timeline;
        for (const QJsonValue &row : data.value("timeline").toArray())
            timeline << QVariantMap{{"date", field(row.toObject().value("date"), 64)}, {"text", field(row.toObject().value("text"), 4000)}};
        m_page = page;
        m_page.insert("body", text.join(QStringLiteral("\n\n")));
        m_page.insert("facts", GBrain::facts(data.value("facts")));
        m_page.insert("links", GBrain::pages(data.value("neighbors")));
        m_page.insert("backlinks", GBrain::pages(data.value("backlinks")));
        m_page.insert("timeline", timeline);
        emit changed();
    });
}

void GBrainPage::closePage() {
    if (m_page.isEmpty())
        return;
    m_page.clear();
    emit changed();
}

void GBrainPage::back() {
    if (m_fromChat) {
        m_page.clear();
        m_fromChat = false;
        hide();
        emit changed();
        return;
    }
    closePage();
}

void GBrainPage::openCitation(const QString &profile, const QString &href) {
    const QVariantMap source = GBrain::citation(href);
    if (source.isEmpty())
        return;
    setProfile(profile);
    if (!m_shown) {
        m_shown = true;
        emit shownChanged();
    }
    m_fromChat = true;
    emit changed();
    const QString slug = source.value("slug").toString(), sourceId = source.value("sourceId").toString();
    if (m_status.value("ready").toBool())
        return openPage(slug, sourceId);
    // Not checked yet: the status first, then the page.
    const int generation = ++m_generation;
    m_client->get(path(QStringLiteral("/status")), query(), [this, generation, slug, sourceId](int code, const QByteArray &body) {
        if (generation != m_generation)
            return;
        if (code != 200)
            return fail(code, body, generation);
        m_status = GBrain::status(QJsonDocument::fromJson(body).object());
        if (!m_status.value("ready").toBool()) {
            m_error = m_status.value("error").toString();
            emit changed();
            return;
        }
        openPage(slug, sourceId);
    });
}

void GBrainPage::findSources(const QString &question) {
    QString q = question.trimmed().left(1000);
    if (q.startsWith(u'-'))
        q = q.mid(1).trimmed();
    if (q.isEmpty() || !m_status.value("ready").toBool())
        return;
    m_sources = {{"question", q}, {"loading", true}};
    emit sourcesChanged();
    QUrlQuery params = query();
    params.addQueryItem(QStringLiteral("limit"), QStringLiteral("8"));
    params.addQueryItem(QStringLiteral("q"), q);
    params.addQueryItem(QStringLiteral("mode"), QStringLiteral("keyword"));
    const QString asked = q;
    // /ask alone: /search and /facts are for you, not for what the bot may see.
    m_client->get(path(QStringLiteral("/ask")), params, [this, asked](int code, const QByteArray &body) {
        if (m_sources.value("question").toString() != asked)
            return;
        const QJsonObject data = QJsonDocument::fromJson(body).object();
        QVariantMap out{{"question", asked}, {"loading", false}};
        if (code != 200 || !data.value("ok").toBool() || !data.value("results").isArray()) {
            out.insert("error", code == 200 ? Words::tr("GBrain returned an incomplete result. Check the add-on's version.")
                                            : Words::tr("GBrain could not complete this request. Check the host and try again."));
        } else {
            out.insert("results", GBrain::pages(data.value("results"), true));
            out.insert("facts", GBrain::facts(data.value("facts"), true));
            if (!data.value("warnings").toArray().isEmpty())
                out.insert("warning", Words::tr("Some GBrain sources were unavailable."));
        }
        m_sources = out;
        emit sourcesChanged();
    });
}

void GBrainPage::write(const QByteArray &verb, const QString &rest, const QJsonObject &body, const QString &done) {
    // The add-on's status again at the write, as HQ 2 does: an older add-on can ignore who may recall a fact.
    m_client->get(path(QStringLiteral("/status")), query(), [this, verb, rest, body, done](int code, const QByteArray &answer) {
        const QVariantMap state = code == 200 ? GBrain::status(QJsonDocument::fromJson(answer).object()) : QVariantMap();
        if (!state.value("canSave").toBool()) {
            emit saved(false, Words::tr("This GBrain can't keep private facts yet, so nothing was saved."));
            return;
        }
        m_client->send(verb, path(rest), query(), body, [this, done](int status, const QByteArray &reply) {
            const bool ok = status >= 200 && status < 300 && QJsonDocument::fromJson(reply).object().value("ok").toBool();
            m_notice = ok ? done : QString();
            emit saved(ok, ok ? done : Words::tr("GBrain didn't say it was saved. Check Facts before trying again."));
            emit changed();
            if (ok && m_shown && m_scope == u"facts")
                read();
        });
    });
}

void GBrainPage::saveFact(const QString &profile, const QString &fact, const QString &visibility) {
    const QString bot = profile.isEmpty() ? QStringLiteral("default") : profile;
    if (bot != m_profile) {
        reset();
        m_profile = bot;
    }
    const QString text = fact.trimmed();
    if (text.isEmpty() || text.size() > 2000 || (visibility != u"private" && visibility != u"world")) {
        emit saved(false, Words::tr("Up to 2,000 characters, Private or Shared."));
        return;
    }
    write("POST", QStringLiteral("/facts"), {{"fact", text}, {"visibility", visibility}, {"provenance", QStringLiteral("Lookout")}},
          Words::tr("Saved to GBrain"));
}

void GBrainPage::correctFact(const QVariantMap &original, const QString &fact) {
    const QString id = original.value("id").toString(), source = original.value("sourceId").toString();
    const QString visibility = original.value("visibility").toString();
    const QString text = fact.trimmed();
    if (!m_status.value("canCorrect").toBool() || !GBrain::validFactId(id) || !GBrain::validSource(source) || text.isEmpty()
        || text.size() > 2000 || (visibility != u"private" && visibility != u"world")) {
        emit saved(false, Words::tr("Refresh the fact before correcting it."));
        return;
    }
    write("PATCH", QStringLiteral("/facts/") + id,
          {{"fact", text}, {"visibility", visibility}, {"source_id", source}, {"entity", original.value("title").toString().left(160)},
           {"kind", original.value("type").toString().isEmpty() ? QStringLiteral("fact") : original.value("type").toString().left(60)}},
          Words::tr("Fact corrected"));
}

void GBrainPage::setAutoRecall(bool on) {
    if (!m_status.value("enabled").toBool())
        return;
    m_client->send("PATCH", path(QStringLiteral("/settings")), query(), {{"auto_recall", on}}, [this, on](int status, const QByteArray &body) {
        const bool confirmed = status == 200 && QJsonDocument::fromJson(body).object().value("settings").toObject().value("auto_recall").toBool() == on;
        if (confirmed)
            m_status.insert("autoRecall", on);
        else
            m_error = Words::tr("The host didn't confirm this setting.");
        emit changed();
    });
}
