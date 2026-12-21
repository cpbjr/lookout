// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "slashmenu.h"

#include <QJsonArray>
#include <QRegularExpression>
#include <QSet>
#include <algorithm>

#include "diagnostics.h"
#include "gatewayclient.h"

namespace Slash {

namespace {
// "Manually compress conversation context (usage: /compress [focus topic])" → the words and the usage.
QPair<QString, QString> splitUsage(const QString &description) {
    static const QRegularExpression usage(QStringLiteral(R"(\s*\(usage:\s*/\S+\s*(.*?)\)\s*$)"));
    const QRegularExpressionMatch m = usage.match(description);
    if (!m.hasMatch())
        return {description.trimmed(), {}};
    return {description.left(m.capturedStart()).trimmed(), m.captured(1).trimmed()};
}

QString slashed(const QString &name) { return name.startsWith(u'/') ? name : u'/' + name; }
} // namespace

QList<Command> fromCatalog(const QJsonObject &catalog) {
    const QJsonObject meta = catalog.value("commands").toObject();
    const QJsonObject skills = catalog.value("skills").toObject();
    const QJsonObject retired = catalog.value("retired").toObject();
    QHash<QString, QString> descriptions;
    for (const QJsonValue &pair : catalog.value("pairs").toArray())
        if (pair.toArray().size() >= 1)
            descriptions.insert(slashed(pair.toArray().at(0).toString()), pair.toArray().at(1).toString());
    QList<Command> out;
    QSet<QString> seen;
    const auto add = [&](const QString &rawName, const QString &description, const QString &category, bool skill) {
        const QString name = slashed(rawName.trimmed());
        if (name.size() < 2 || seen.contains(name) || retired.contains(name))
            return;
        const QJsonObject mine = meta.value(name).toObject();
        // The desktop shows these elsewhere, as the model picker shows /model.
        if (mine.value("desktop").toString() == QLatin1String("hidden"))
            return;
        seen.insert(name);
        const auto [words, usage] = splitUsage(description);
        Command command{name, words, usage, category, skill, skill || !mine.value("argument_mode").toString().isEmpty()};
        out.append(command);
    };
    const QJsonArray categories = catalog.value("categories").toArray();
    for (const QJsonValue &value : categories) {
        const QJsonObject category = value.toObject();
        for (const QJsonValue &pair : category.value("pairs").toArray())
            add(pair.toArray().at(0).toString(), pair.toArray().at(1).toString(), category.value("name").toString(), false);
    }
    if (categories.isEmpty())
        for (auto it = descriptions.begin(); it != descriptions.end(); ++it)
            if (!skills.contains(it.key()))
                add(it.key(), it.value(), QObject::tr("Commands"), false);
    for (auto it = skills.begin(); it != skills.end(); ++it)
        add(it.key(), descriptions.value(slashed(it.key())), QObject::tr("Skills"), true);
    return out;
}

QList<Command> matching(const QList<Command> &commands, const QString &query) {
    const QString q = query.trimmed().toLower();
    if (q.isEmpty())
        return commands;
    QList<Command> starts, holds;
    for (const Command &command : commands) {
        const QString bare = command.name.mid(1).toLower();
        if (bare.startsWith(q))
            starts.append(command);
        else if (bare.contains(q))
            holds.append(command);
    }
    return starts + holds;
}

QPair<QString, QString> parse(const QString &text) {
    const QString t = text.trimmed();
    if (!t.startsWith(u'/'))
        return {};
    const qsizetype space = t.indexOf(QRegularExpression(QStringLiteral("\\s")));
    const QString name = (space < 0 ? t.mid(1) : t.mid(1, space - 1)).toLower();
    const QString arg = space < 0 ? QString() : t.mid(space + 1).trimmed();
    return {name, arg};
}

} // namespace Slash

SlashMenu::SlashMenu(QObject *parent) : QObject(parent) {
    m_debounce.setSingleShot(true);
    m_debounce.setInterval(60);
    connect(&m_debounce, &QTimer::timeout, this, &SlashMenu::complete);
}

bool SlashMenu::knows(const QString &name) const {
    const QString wanted = name.startsWith(u'/') ? name : u'/' + name;
    return std::any_of(m_catalog.begin(), m_catalog.end(), [&](const Slash::Command &c) { return c.name == wanted; });
}

void SlashMenu::reset() {
    ++m_generation;
    m_catalog.clear();
    m_catalogLoaded = m_catalogLoading = m_catalogFailed = false;
    m_completeUnsupported = false;
    m_completedFor.clear();
    m_completions.clear();
    close();
}

void SlashMenu::close() {
    m_debounce.stop();
    m_text.clear();
    if (!m_open && m_rows.isEmpty())
        return;
    m_open = false;
    m_rows.clear();
    m_items.clear();
    emit changed();
}

void SlashMenu::setText(const QString &text) {
    // Only the whole field, and only a command's name with what follows it on one line.
    static const QRegularExpression trigger(QStringLiteral(R"(^/(?:[a-zA-Z][\w-]*(?:[ \t]+[^\n]*)?)?$)"));
    if (!trigger.match(text).hasMatch()) {
        close();
        return;
    }
    m_text = text;
    if (!m_catalogLoaded && !m_catalogLoading && !m_catalogFailed)
        loadCatalog();
    if (!m_completeUnsupported && text.size() > 1)
        m_debounce.start();
    rebuild();
}

void SlashMenu::loadCatalog() {
    if (!m_client)
        return;
    m_catalogLoading = true;
    const int generation = m_generation;
    m_client->call(QStringLiteral("commands.catalog"), m_scope ? m_scope() : QJsonObject{},
                   [this, generation](const QJsonValue &result, const QJsonObject &error) {
        if (generation != m_generation)
            return;
        m_catalogLoading = false;
        if (!error.isEmpty()) {
            m_catalogFailed = true;
            Diagnostics::Log::instance().error(QStringLiteral("Commands didn’t load: ") + error.value("message").toString());
        } else {
            m_catalog = Slash::fromCatalog(result.toObject());
            m_catalogLoaded = true;
        }
        if (!m_text.isEmpty())
            rebuild();
    });
}

void SlashMenu::complete() {
    if (!m_client || m_text.isEmpty() || m_completeUnsupported)
        return;
    const QString asked = m_text;
    const int generation = m_generation;
    const int asking = ++m_completeGeneration;
    QJsonObject params = m_scope ? m_scope() : QJsonObject{};
    params.insert("text", asked);
    m_client->call(QStringLiteral("complete.slash"), params, [this, generation, asking, asked](const QJsonValue &result, const QJsonObject &error) {
        if (generation != m_generation || asking != m_completeGeneration)
            return; // an answer for an older query
        if (!error.isEmpty()) {
            m_completeUnsupported = error.value("code").toInt() == -32601;
            return; // the local list stays
        }
        m_completedFor = asked;
        m_completions.clear();
        for (const QJsonValue &value : result.toObject().value("items").toArray())
            if (!value.toObject().value("text").toString().isEmpty())
                m_completions.append(value.toObject());
        m_replaceFrom = result.toObject().value("replace_from").isDouble() ? result.toObject().value("replace_from").toInt() : -1;
        if (m_text == asked)
            rebuild();
    });
}

void SlashMenu::rebuild() {
    m_rows.clear();
    m_items.clear();
    const QString query = m_text.mid(1);
    const bool arguments = query.contains(QRegularExpression(QStringLiteral("\\s")));
    const bool answered = m_completedFor == m_text;
    const auto header = [this](const QString &title) { m_rows.append(QVariantMap{{"kind", "header"}, {"title", title}}); };
    const auto addItem = [this](const Item &item) {
        m_rows.append(QVariantMap{{"kind", item.kind}, {"title", item.title}, {"detail", item.detail}, {"index", m_items.size()}});
        m_items.append(item);
    };
    const auto commandItem = [](const Slash::Command &command) {
        const QString detail = command.usage.isEmpty() ? command.description
                                                       : command.description + QStringLiteral(" · ") + command.usage;
        return Item{QStringLiteral("command"), command.name, detail, command.takesArgument ? command.name + u' ' : command.name,
                    !command.takesArgument};
    };

    if (arguments) {
        // A command's options, as the gateway lists them.
        if (answered && !m_completions.isEmpty()) {
            header(tr("Options"));
            const int from = m_replaceFrom >= 0 ? qMin<int>(m_replaceFrom, m_text.size()) : m_text.lastIndexOf(u' ') + 1;
            for (const QJsonObject &option : std::as_const(m_completions)) {
                const QString text = option.value("text").toString();
                addItem({QStringLiteral("option"), option.value("display").toString(text), option.value("meta").toString(),
                         m_text.left(from) + text, false});
            }
        }
    } else {
        QList<Slash::Command> shown = Slash::matching(m_catalog, query);
        if (answered && !query.isEmpty()) {
            // The gateway's ranking, with what the catalog knows of each; a name the catalog lacks keeps the gateway's words.
            QList<Slash::Command> ranked;
            QSet<QString> seen;
            for (const QJsonObject &item : std::as_const(m_completions)) {
                const QString name = item.value("text").toString().trimmed();
                const QString full = name.startsWith(u'/') ? name : u'/' + name;
                if (seen.contains(full))
                    continue;
                seen.insert(full);
                const auto known = std::find_if(m_catalog.begin(), m_catalog.end(), [&](const Slash::Command &c) { return c.name == full; });
                if (known != m_catalog.end()) {
                    ranked.append(*known);
                } else {
                    const bool skill = item.value("kind").toString() == QLatin1String("skill");
                    ranked.append({full, item.value("meta").toString(), {}, skill ? tr("Skills") : tr("Commands"), skill, skill});
                }
            }
            if (!ranked.isEmpty())
                shown = ranked;
        }
        if (query.isEmpty()) {
            QString category;
            for (const Slash::Command &command : std::as_const(shown)) {
                if (command.category != category) {
                    category = command.category;
                    header(category);
                }
                addItem(commandItem(command));
            }
        } else {
            QList<Slash::Command> commands, skills;
            for (const Slash::Command &command : std::as_const(shown))
                (command.skill ? skills : commands).append(command);
            if (!commands.isEmpty())
                header(tr("Commands"));
            for (const Slash::Command &command : std::as_const(commands))
                addItem(commandItem(command));
            if (!skills.isEmpty())
                header(tr("Skills"));
            for (const Slash::Command &command : std::as_const(skills))
                addItem(commandItem(command));
        }
    }
    if (m_items.isEmpty()) {
        if (m_catalogLoading && !arguments)
            m_rows.append(QVariantMap{{"kind", "loading"}, {"title", tr("Loading commands…")}});
        else if (!arguments && (m_catalogLoaded || answered))
            m_rows.append(QVariantMap{{"kind", "empty"}, {"title", tr("No matches.")}});
    }
    // A catalog that didn't load, or a command with no options, shows nothing: what's typed still runs on Send.
    m_open = !m_rows.isEmpty();
    emit changed();
}

QVariantMap SlashMenu::pick(int index) const {
    if (index < 0 || index >= m_items.size())
        return {};
    const Item &item = m_items.at(index);
    return {{"action", item.sends ? QStringLiteral("send") : QStringLiteral("insert")}, {"text", item.insert}};
}
