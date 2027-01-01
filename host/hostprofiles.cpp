// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "hostserver.h"

#include "secretstore.h"

#include <QCoreApplication>
#include <QDir>
#include <QJsonArray>
#include <QRegularExpression>
#include <QTcpSocket>

// More than one Bot on this computer (docs/own-bots.md, step 4b): Hermes' profile calls as Lookout's New Bot, Edit Bot,
// the bots list and Settings › Bot Profiles make them. A new Bot takes the model and key of the one it's cloned from,
// and its own folder; its SOUL.md is its instructions, said to the model before every chat.

namespace {
struct Words {
    Q_DECLARE_TR_FUNCTIONS(HostProfiles)
};
bool validName(const QString &name) {
    static const QRegularExpression rule(QStringLiteral("^[a-z0-9][a-z0-9_-]*$"));
    return name.size() <= 64 && rule.match(name).hasMatch();
}
} // namespace

QString HostServer::displayName(const HostStore::Bot &bot) {
    const QString title = bot.meta.value("title").toString().trimmed();
    return !title.isEmpty() ? title : !bot.displayName.isEmpty() ? bot.displayName : bot.name;
}

QJsonObject HostServer::profileCall(const QString &method, const QJsonObject &params, int *code, QString *error) {
    const auto refuse = [&](int c, const QString &words) {
        *code = c;
        *error = words;
        return QJsonObject();
    };
    const QString name = params.value("name").toString().trimmed();
    if (method == u"profiles.create") {
        if (!validName(name))
            return refuse(4000, Words::tr("A Bot's name is lowercase letters, numbers, - and _, starting with a letter or number."));
        if (m_store.bot(name))
            return refuse(4090, Words::tr("There's a Bot called %1 already.").arg(name));
        const QString from = params.value("clone_from").toString().isEmpty() ? defaultBot() : params.value("clone_from").toString();
        const auto source = m_store.bot(from);
        if (!source)
            return refuse(4040, Words::tr("This Bot is gone."));
        HostStore::Bot bot{name, QString(), source->provider, source->baseUrl, source->model};
        if (!m_store.saveBot(bot))
            return refuse(5000, Words::tr("Couldn't save the Bot. Check that the disk has room."));
        m_store.setBotDetails(name, {}, params.value("soul").toString(), params.value("description").toString().left(2000));
        // The same sign-in as the Bot it came from (Hermes' share_auth): its key, in the keyring under the new name.
        if (m_secrets && params.value("share_auth").toBool(true))
            if (const QString key = keyFor(from); !key.isEmpty()) {
                QString why;
                m_secrets->store(keyEntry(name), key, &why);
            }
        QDir().mkpath(folder(name));
        QFile::setPermissions(folder(name), QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        emitEvent(QStringLiteral("profiles.changed"), QString());
        return {{"name", name}, {"ok", true}};
    }
    if (method == u"profiles.configure") {
        const auto bot = m_store.bot(name);
        if (!bot)
            return refuse(4040, Words::tr("This Bot is gone."));
        QJsonObject meta = bot->meta;
        if (params.value("ui_meta").toObject().value("hermes-bots").isObject())
            meta = params.value("ui_meta").toObject().value("hermes-bots").toObject();
        const QString description = params.contains("description") ? params.value("description").toString().left(2000) : bot->description;
        if (!m_store.setBotDetails(name, meta, bot->soul, description))
            return refuse(5000, Words::tr("Couldn't save the Bot. Check that the disk has room."));
        emitEvent(QStringLiteral("profiles.changed"), QString());
        return {{"name", name}, {"ok", true}};
    }
    if (method == u"setup.runtime_check") {
        const auto bot = m_store.bot(params.value("profile").toString().isEmpty() ? defaultBot() : params.value("profile").toString());
        if (!bot)
            return refuse(4040, Words::tr("This Bot is gone."));
        // A model, and a key where the provider needs one: Ollama on this computer and the apps sign in their own way.
        const bool local = bot->baseUrl.contains(u"127.0.0.1") || bot->baseUrl.contains(u"localhost");
        const bool app = bot->provider == u"claude-code" || bot->provider == u"codex";
        const bool ready = !bot->model.isEmpty() && (local || app || !keyFor(bot->name).isEmpty());
        return {{"ok", ready}};
    }
    return refuse(-32601, QStringLiteral("unknown method %1").arg(method));
}

void HostServer::profileHttp(QTcpSocket *socket, const QByteArray &method, const QString &path, const QJsonObject &json) {
    if (path == u"/api/profiles") {
        if (method != "GET")
            return respond(socket, 405, {{"detail", "Method not allowed"}});
        QJsonArray rows;
        for (const HostStore::Bot &b : m_store.bots())
            rows << QJsonObject{{"name", b.name}, {"path", folder(b.name)}, {"is_default", b.name == defaultBot()}, {"model", b.model},
                                {"provider", b.provider}, {"display_name", displayName(b)}, {"skill_count", 0}};
        return respond(socket, 200, {{"profiles", rows}});
    }
    const QStringList parts = path.mid(QStringLiteral("/api/profiles/").size()).split(u'/');
    const QString name = QUrl::fromPercentEncoding(parts.value(0).toUtf8());
    const auto bot = m_store.bot(name);
    if (!bot)
        return respond(socket, 404, {{"detail", Words::tr("This Bot is gone.")}});
    // SOUL.md: what the Bot is told before every chat.
    if (parts.value(1) == u"soul") {
        if (method == "GET")
            return respond(socket, 200, {{"content", bot->soul}, {"exists", !bot->soul.isEmpty()}});
        if (method == "PUT") {
            const QString soul = json.value("content").toString();
            if (soul.size() > 100000)
                return respond(socket, 400, {{"detail", Words::tr("These instructions are too long.")}});
            if (!m_store.setBotDetails(name, bot->meta, soul, bot->description))
                return respond(socket, 500, {{"detail", Words::tr("Couldn't save the Bot. Check that the disk has room.")}});
            return respond(socket, 200, {{"ok", true}});
        }
        return respond(socket, 405, {{"detail", "Method not allowed"}});
    }
    if (!parts.value(1).isEmpty())
        return respond(socket, 404, {{"detail", "Not found"}});
    if (method == "PATCH") {
        const QString to = json.value("new_name").toString().trimmed();
        if (!validName(to))
            return respond(socket, 400, {{"detail", Words::tr("A Bot's name is lowercase letters, numbers, - and _, starting with a letter or number.")}});
        if (m_store.bot(to))
            return respond(socket, 409, {{"detail", Words::tr("There's a Bot called %1 already.").arg(to)}});
        for (const Run &run : std::as_const(m_runs))
            if (run.bot == name)
                return respond(socket, 409, {{"detail", Words::tr("%1 is answering. Rename it once it's done.").arg(displayName(*bot))}});
        const QString key = keyFor(name);
        if (!m_store.renameBot(name, to))
            return respond(socket, 500, {{"detail", Words::tr("Couldn't rename the Bot. Check that the disk has room.")}});
        if (m_secrets && !key.isEmpty()) {
            QString why;
            if (m_secrets->store(keyEntry(to), key, &why))
                m_secrets->remove(keyEntry(name), &why);
        }
        // Its folder moves with it, unless a folder of that name is there already.
        if (QFileInfo(folder(name)).isDir() && !QFileInfo::exists(folder(to)))
            QDir().rename(folder(name), folder(to));
        emitEvent(QStringLiteral("profiles.changed"), QString());
        return respond(socket, 200, {{"ok", true}, {"name", to}});
    }
    if (method == "DELETE") {
        if (m_store.bots().size() <= 1)
            return respond(socket, 400, {{"detail", Words::tr("There's always one Bot on this computer.")}});
        for (const Run &run : std::as_const(m_runs))
            if (run.bot == name)
                return respond(socket, 409, {{"detail", Words::tr("%1 is answering. Delete it once it's done.").arg(displayName(*bot))}});
        if (!m_store.removeBot(name))
            return respond(socket, 500, {{"detail", Words::tr("Couldn't delete the Bot.")}});
        if (m_secrets) {
            QString why;
            m_secrets->remove(keyEntry(name), &why);
        }
        emitEvent(QStringLiteral("profiles.changed"), QString());
        return respond(socket, 200, {{"ok", true}});
    }
    respond(socket, 405, {{"detail", "Method not allowed"}});
}
