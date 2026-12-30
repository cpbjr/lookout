// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "gatewaysync.h"

#include <QDateTime>
#include <QJsonDocument>
#include <cmath>

#include "gatewayclient.h"

namespace {
constexpr int MaxBytes = 60000;   // under the gateway's 64 KB cap per write
constexpr int MaxTries = 6;

bool isEnvelope(const QJsonValue &raw) {
    const QJsonObject o = raw.toObject();
    return o.value("v").toInt() == 1 && o.value("at").isDouble() && o.contains("data") && !o.value("data").isNull();
}
} // namespace

GatewaySync::GatewaySync(GatewayClient *client, QObject *parent) : QObject(parent), m_client(client) {
    m_timer.setSingleShot(true);
    m_timer.setInterval(600);
    connect(&m_timer, &QTimer::timeout, this, &GatewaySync::flush);
    m_poll.setInterval(60000);
    connect(&m_poll, &QTimer::timeout, this, &GatewaySync::pullNow);
    m_poll.start();
}

void GatewaySync::pullNow() {
    if (!m_client || m_scope.isEmpty() || m_flushing || m_client->status() != GatewayClient::Status::Connected)
        return;
    const QString scope = m_scope;
    m_client->call(QStringLiteral("profiles.list"), QJsonObject{{"include_sessions", false}},
                   [this, scope](const QJsonValue &result, const QJsonObject &error) {
        if (error.isEmpty() && scope == m_scope)
            pulled(result.toObject());
    });
}

void GatewaySync::add(const Document &document) { m_documents << document; }

GatewaySync::State GatewaySync::state(const QString &name) const {
    const QJsonObject o = m_saved.value(m_scope).toObject().value(name).toObject();
    return {o.value("base").toDouble(), o.value("pending").toBool(), o.value("known")};
}

void GatewaySync::save(const QString &name, const State &s) {
    if (m_scope.isEmpty())
        return;
    QJsonObject mine = m_saved.value(m_scope).toObject();
    QJsonObject o{{"base", s.base}, {"pending", s.pending}};
    if (!s.known.isUndefined() && !s.known.isNull())
        o.insert("known", s.known);
    mine.insert(name, o);
    m_saved.insert(m_scope, mine);
    emit settingsChanged();
}

bool GatewaySync::pending(const QString &name) const { return state(name).pending; }

void GatewaySync::setSaved(const QJsonObject &saved) { m_saved = saved; }

void GatewaySync::setScope(const QString &gateway) {
    if (gateway == m_scope)
        return;
    m_scope = gateway;
    m_lastRaw.clear();
    m_failures = 0;
    m_cantWrite = false;
    m_timer.stop();
}

namespace {
// Nothing of this device's to share: no pins, no names, no removals (empty lists and objects all the way down).
bool emptyDocument(const QJsonValue &value) {
    if (value.isUndefined() || value.isNull())
        return true;
    if (value.isArray())
        return value.toArray().isEmpty();
    if (value.isObject()) {
        const QJsonObject o = value.toObject();
        for (auto it = o.begin(); it != o.end(); ++it)
            if (!emptyDocument(it.value()))
                return false;
        return true;
    }
    return false;
}
} // namespace

void GatewaySync::changed(const QString &name) {
    if (m_scope.isEmpty() || m_adopting.contains(name))
        return;
    for (const Document &d : std::as_const(m_documents)) {
        if (d.name != name)
            continue;
        State s = state(name);
        const QJsonValue mine = d.value();
        const auto blank = [&d](const QJsonValue &v) { return d.blank ? d.blank(v) || emptyDocument(v) : emptyDocument(v); };
        if (mine == s.known || (s.base == 0 && blank(s.known) && blank(mine)))
            return;
        if (!s.pending) {
            s.pending = true;
            save(name, s);
        }
        m_failures = 0;
        m_cantWrite = false;
        arm(m_timer.interval());
        return;
    }
}

QJsonObject GatewaySync::defaultRow(const QJsonObject &list) {
    const QJsonArray rows = list.value("profiles").toArray();
    for (const QJsonValue &v : rows)
        if (v.toObject().value("name").toString() == u"default")
            return v.toObject();
    for (const QJsonValue &v : rows)
        if (v.toObject().value("is_default").toBool())
            return v.toObject();
    return {};
}

void GatewaySync::adopt(const Document &document, const QJsonObject &envelope, Merge merge) {
    State s = state(document.name);
    const QJsonValue base = s.base == 0 ? QJsonValue() : s.known;
    m_adopting << document.name;
    document.adopt(envelope.value("data"), merge, base);
    m_adopting.remove(document.name);
    s.known = merge == Merge::Replace ? document.value() : envelope.value("data");
    save(document.name, s);
}

void GatewaySync::pulled(const QJsonObject &profilesList) {
    if (m_scope.isEmpty())
        return;
    const QJsonObject row = defaultRow(profilesList);
    if (row.isEmpty())
        return;
    const QJsonObject meta = row.value("ui_meta").toObject();
    bool waits = false;
    for (const Document &d : std::as_const(m_documents)) {
        const QJsonValue raw = meta.value(key(d.name));
        if (m_lastRaw.contains(d.name) && m_lastRaw.value(d.name) == raw) {
            waits = waits || state(d.name).pending;
            continue;
        }
        m_lastRaw.insert(d.name, raw);
        State s = state(d.name);
        if (!isEnvelope(raw)) {
            // None on the gateway yet: this device's copy goes up, when it has one.
            if (!s.pending && !(d.blank ? d.blank(d.value()) : emptyDocument(d.value()))) {
                s.pending = true;
                save(d.name, s);
            }
            waits = waits || s.pending;
            continue;
        }
        const QJsonObject envelope = raw.toObject();
        const double at = envelope.value("at").toDouble();
        if (at <= s.base || s.pending) {
            waits = waits || s.pending;
            continue;
        }
        adopt(d, envelope, s.base == 0 ? Merge::FirstContact : Merge::Replace);
        s = state(d.name);
        s.base = at;
        // A first contact that kept something of this device's owes a write.
        s.pending = d.value() != envelope.value("data");
        save(d.name, s);
        waits = waits || s.pending;
    }
    if (waits && !m_timer.isActive() && !m_flushing && !m_cantWrite && m_failures < MaxTries)
        arm(m_timer.interval());
}

void GatewaySync::arm(int ms) { m_timer.start(ms); }

void GatewaySync::flush() {
    if (!m_client || m_flushing || m_cantWrite || m_scope.isEmpty() || m_client->status() != GatewayClient::Status::Connected)
        return;
    bool any = false;
    for (const Document &d : std::as_const(m_documents))
        any = any || state(d.name).pending;
    if (!any)
        return;
    m_flushing = true;
    const QString scope = m_scope;
    m_client->call(QStringLiteral("profiles.list"), QJsonObject{{"include_sessions", false}},
                   [this, scope](const QJsonValue &result, const QJsonObject &error) {
        if (scope != m_scope) {
            m_flushing = false;
            return;
        }
        const QJsonObject row = defaultRow(result.toObject());
        if (!error.isEmpty() || row.isEmpty()) {
            m_flushing = false;
            if (++m_failures < MaxTries)
                arm(int(qMin(30000.0, 1000.0 * std::pow(2.0, m_failures - 1))));
            return;
        }
        const QString profile = row.value("name").toString(QStringLiteral("default"));
        const bool swap = row.value("ui_meta_revisions").isObject();
        const QJsonObject remoteMeta = row.value("ui_meta").toObject();
        const QJsonObject revisions = row.value("ui_meta_revisions").toObject();
        QJsonObject meta, expected;
        QHash<QString, QPair<double, QJsonValue>> written;
        int total = 0;
        for (const Document &d : std::as_const(m_documents)) {
            State s = state(d.name);
            if (!s.pending)
                continue;
            const QJsonValue raw = remoteMeta.value(key(d.name));
            const bool has = isEnvelope(raw);
            const double remoteAt = has ? raw.toObject().value("at").toDouble() : 0;
            if (has && remoteAt > s.base) {
                // Another device wrote since: its copy comes in under this device's change.
                adopt(d, raw.toObject(), s.base == 0 ? Merge::FirstContact : Merge::Rebase);
                s = state(d.name);
                s.base = remoteAt;
                save(d.name, s);
            }
            const QJsonValue value = d.value();
            if (has && raw.toObject().value("data") == value) {
                s.pending = false;
                s.base = remoteAt;
                s.known = value;
                save(d.name, s);
                continue;
            }
            const double at = std::max({double(QDateTime::currentMSecsSinceEpoch()), remoteAt + 1, s.base + 1});
            const QJsonObject envelope{{"v", 1}, {"at", at}, {"by", m_device}, {"data", value}};
            const int size = int(QJsonDocument(envelope).toJson(QJsonDocument::Compact).size());
            if (size > MaxBytes) {
                // Past the gateway's limit: it stays on this device.
                s.pending = false;
                s.known = value;
                save(d.name, s);
                continue;
            }
            if (total + size > MaxBytes)
                continue; // the next write takes it
            total += size;
            meta.insert(key(d.name), envelope);
            expected.insert(key(d.name), revisions.value(key(d.name)).toInt(0));
            written.insert(d.name, {at, value});
        }
        if (meta.isEmpty()) {
            m_flushing = false;
            return;
        }
        QJsonObject params{{"name", profile}, {"ui_meta", meta}};
        if (swap)
            params.insert("ui_meta_expected_revisions", expected);
        m_client->call(QStringLiteral("profiles.configure"), params, [this, scope, written](const QJsonValue &answer, const QJsonObject &error) {
            m_flushing = false;
            if (scope != m_scope)
                return;
            const QJsonValue applied = answer.toObject().value("applied").toObject().value("ui_meta");
            if (!error.isEmpty() && (error.value("code").toInt() == -32601 || error.value("code").toInt() == 4000)) {
                m_cantWrite = true; // an older Hermes that can't keep them: the next change tries again
                return;
            }
            if (error.isEmpty() && !applied.isBool()) {
                m_cantWrite = true; // it answered without keeping ui_meta
                return;
            }
            if (!error.isEmpty() || !applied.toBool()) {
                // A conflict or a refusal: read again and try, up to six times.
                if (++m_failures < MaxTries)
                    arm(int(qMin(30000.0, 1000.0 * std::pow(2.0, m_failures - 1))));
                return;
            }
            m_failures = 0;
            bool again = false;
            for (const Document &d : std::as_const(m_documents)) {
                if (!written.contains(d.name))
                    continue;
                State s = state(d.name);
                s.base = written.value(d.name).first;
                s.known = written.value(d.name).second;
                // A change made while the write was out is still waiting.
                s.pending = d.value() != s.known;
                again = again || s.pending;
                save(d.name, s);
                m_lastRaw.remove(d.name);
                emit this->written(d.name);
            }
            for (const Document &d : std::as_const(m_documents))
                again = again || state(d.name).pending;
            if (again)
                arm(m_timer.interval());
        });
    });
}

QJsonArray GatewaySync::merged(const QJsonArray &remote, const QJsonArray &local, const QJsonArray &base) {
    QHash<QString, QJsonObject> baseById, localById;
    for (const QJsonValue &v : base)
        baseById.insert(v.toObject().value("id").toString(), v.toObject());
    for (const QJsonValue &v : local)
        localById.insert(v.toObject().value("id").toString(), v.toObject());
    QSet<QString> remoteIds;
    for (const QJsonValue &v : remote)
        remoteIds << v.toObject().value("id").toString();
    QJsonArray out;
    for (const QJsonValue &v : local) {
        const QString id = v.toObject().value("id").toString();
        if (!baseById.contains(id) && !remoteIds.contains(id))
            out << v; // added here
    }
    for (const QJsonValue &v : remote) {
        const QString id = v.toObject().value("id").toString();
        if (baseById.contains(id) && !localById.contains(id))
            continue; // dropped here
        if (localById.contains(id) && baseById.contains(id) && localById.value(id) != baseById.value(id))
            out << localById.value(id); // changed here
        else
            out << v;
    }
    return out;
}
