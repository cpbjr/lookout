// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "hostserver.h"

#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QRegularExpression>
#include <QTcpSocket>
#include <QUrlQuery>

// Notes and skills for Bots on this computer (docs/own-bots.md, step 4b), as HQ 2's host keeps them.
// Notes: one Markdown list per Bot, in host.db, 12,000 characters at most, said to the model before every chat. The
// Bot adds with remember and takes out with forget; after a chat opened a web page, a note waits for your yes first,
// because it goes into every later chat. You read and change them in Bots on This Computer.
// Skills: folders with a SKILL.md (the Agent Skills format) in ~/Lookout/Skills. Every Bot is told each one's name
// and description; use_skill gives it the instructions and its files, read_skill_file one of them. A skill widens
// nothing: its commands still ask.

namespace {
struct Words {
    Q_DECLARE_TR_FUNCTIONS(HostNotes)
};
constexpr int NotesLimit = 12000;
constexpr qint64 SkillFileLimit = 256 * 1024;

// The frontmatter's name and description, as the Agent Skills format puts them.
QJsonObject frontmatter(const QString &text) {
    QJsonObject out;
    if (!text.startsWith(u"---"))
        return out;
    const qsizetype end = text.indexOf(QStringLiteral("\n---"), 3);
    if (end < 0)
        return out;
    for (const QString &line : text.mid(3, end - 3).split(u'\n')) {
        const qsizetype colon = line.indexOf(u':');
        if (colon <= 0 || line.startsWith(u' '))
            continue;
        QString value = line.mid(colon + 1).trimmed();
        if (value.size() >= 2 && (value.startsWith(u'"') || value.startsWith(u'\'')) && value.endsWith(value.front()))
            value = value.mid(1, value.size() - 2);
        out.insert(line.left(colon).trimmed(), value);
    }
    return out;
}
} // namespace

QString HostServer::skillsHome() const {
    if (!m_skillsHome.isEmpty())
        return m_skillsHome;
    const QString bots = m_botsHome.isEmpty() ? QDir::homePath() + QStringLiteral("/Lookout/Bots") : m_botsHome;
    return QDir::cleanPath(bots + QStringLiteral("/../Skills"));
}

QList<HostServer::Skill> HostServer::skills() const {
    QList<Skill> out;
    const QDir home(skillsHome());
    for (const QFileInfo &dir : home.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
        if (dir.isSymLink())
            continue;
        QFile file(dir.absoluteFilePath() + QStringLiteral("/SKILL.md"));
        if (!file.open(QIODevice::ReadOnly) || file.size() > SkillFileLimit)
            continue;
        const QString text = QString::fromUtf8(file.readAll());
        const QJsonObject meta = frontmatter(text);
        Skill skill;
        skill.name = meta.value("name").toString().trimmed().isEmpty() ? dir.fileName() : meta.value("name").toString().trimmed();
        skill.description = meta.value("description").toString().trimmed().left(1024);
        skill.folder = dir.absoluteFilePath();
        skill.text = text;
        out << skill;
    }
    return out;
}

std::optional<HostServer::Skill> HostServer::skill(const QString &name) const {
    for (const Skill &s : skills())
        if (s.name == name || QFileInfo(s.folder).fileName() == name)
            return s;
    return std::nullopt;
}

QString HostServer::notesAndSkills(const HostStore::Bot &bot) const {
    QStringList parts;
    parts << Words::tr("Lookout keeps your notes: there is no notes file. Save a lasting fact about the person or the work with "
                       "remember, without being asked, and take out one that is wrong or old with forget.");
    if (!bot.notes.trimmed().isEmpty())
        parts << Words::tr("Your notes so far:") + u'\n' + bot.notes.trimmed();
    const QList<Skill> all = skills();
    if (!all.isEmpty()) {
        QStringList lines;
        for (const Skill &s : all)
            lines << QStringLiteral("- %1: %2").arg(s.name, s.description.isEmpty() ? Words::tr("(no description)") : s.description);
        parts << Words::tr("Your skills. When one fits, read it with use_skill first, then follow it:") + u'\n' + lines.join(u'\n');
    }
    parts << tileWords() << taskWords();
    return parts.join(QStringLiteral("\n\n"));
}

bool HostServer::ownTool(const QString &chat, const QString &name, const QJsonObject &args,
                         std::function<void(const QJsonObject &result)> done) {
    if (name.startsWith(u"tasks_"))
        return taskTool(chat, name, args, done);
    if (name == u"save_tile" || name == u"read_tile")
        return tileTool(chat, name, args, done);
    if (name == u"remember" || name == u"forget") {
        const QString bot = m_runs.value(chat).bot;
        const QString line = args.value("text").toString().trimmed().replace(u'\n', u' ');
        if (line.isEmpty()) {
            done({{"error", Words::tr("Say what to keep, in a line.")}});
            return true;
        }
        const auto save = [this, bot, line, name, done] {
            const auto b = m_store.bot(bot);
            if (!b)
                return done({{"error", Words::tr("This Bot is gone.")}});
            QStringList notes = b->notes.split(u'\n', Qt::SkipEmptyParts);
            const QString item = QStringLiteral("- ") + line;
            if (name == u"forget") {
                const qsizetype before = notes.size();
                notes.removeIf([&](const QString &n) { return n.trimmed() == item || n.trimmed() == line; });
                if (notes.size() == before)
                    return done({{"error", Words::tr("There's no note that says that. Use its exact words.")}});
            } else {
                if (notes.contains(item))
                    return done({{"success", true}, {"note", line}});
                notes << item;
            }
            const QString text = notes.join(u'\n');
            if (text.size() > NotesLimit)
                return done({{"error", Words::tr("Your notes are full (%1 characters). Take out an old one with forget first.").arg(NotesLimit)}});
            m_store.setBotNotes(bot, text);
            done({{"success", true}, {"note", line}});
        };
        // After a web page, a note waits for the person: it goes into every later chat.
        if (name == u"remember" && m_webChats.contains(chat) && accessOf(bot) != u"full") {
            askFirstWith(chat, name, {{"command", Words::tr("Save a note: %1").arg(line.left(500))},
                                      {"description", Words::tr("This chat opened a web page; the note goes into every later chat")}},
                         [save, done](const QString &choice) {
                if (choice == u"once" || choice == u"session" || choice == u"always")
                    return save();
                done({{"error", Words::tr("The person said no, so the note wasn't saved. Don't try another way.")}});
            });
            return true;
        }
        save();
        return true;
    }
    if (name == u"save_skill") {
        // A skill changes what every Bot does from then on: the person reads all of it and decides, every time.
        static const QRegularExpression rule(QStringLiteral("^[a-z0-9]+(-[a-z0-9]+)*$"));
        const QString skillName = args.value("name").toString().trimmed();
        const QString description = args.value("description").toString().simplified();
        const QString instructions = args.value("instructions").toString().trimmed();
        if (skillName.size() > 64 || !rule.match(skillName).hasMatch()) {
            done({{"error", Words::tr("Name it with small letters, numbers and single hyphens, up to 64 characters.")}});
            return true;
        }
        if (description.isEmpty() || description.size() > 1024 || instructions.isEmpty() || instructions.size() > 60000) {
            done({{"error", Words::tr("Give what it does and when to use it (up to 1,024 characters), and its instructions (up to 60,000).")}});
            return true;
        }
        const auto old = skill(skillName);
        const QString folder = old ? old->folder : skillsHome() + u'/' + skillName;
        const QString text = QStringLiteral("---\nname: %1\ndescription: %2\n---\n\n%3\n").arg(skillName, description, instructions);
        QFile before(folder + QStringLiteral("/SKILL.md"));
        if (old && before.open(QIODevice::ReadOnly) && QString::fromUtf8(before.readAll()) == text) {
            done({{"success", true}, {"said", Words::tr("This skill already says exactly that.")}});
            return true;
        }
        const QString title = old ? Words::tr("Change a skill") : Words::tr("Save a new skill");
        const QString detail = Words::tr("Name: %1\n\nWhen to use it: %2\n\nInstructions:\n%3").arg(skillName, description, instructions.left(8000))
                               + (instructions.size() > 8000 ? QStringLiteral("\n…") : QString());
        askFirstWith(chat, name, {{"command", title + QStringLiteral(": ") + detail},
                                  {"description", Words::tr("Every Bot on this computer follows what it says from now on")}, {"once_only", true}},
                     [this, folder, text, old, done](const QString &choice) {
            if (choice != u"once")
                return done({{"error", Words::tr("The person said no to this skill. Don't save it another way; go on without it.")}});
            QDir().mkpath(folder);
            QFile f(folder + QStringLiteral("/SKILL.md"));
            if (QFileInfo(f.fileName()).isSymLink() || !f.open(QIODevice::WriteOnly | QIODevice::Truncate) || f.write(text.toUtf8()) < 0)
                return done({{"error", Words::tr("Couldn't save the skill.")}});
            done({{"success", true},
                  {"said", old ? Words::tr("Changed the skill. It counts from the next message.") : Words::tr("Saved the skill. You have it from the next message.")}});
        });
        return true;
    }
    if (name == u"use_skill" || name == u"read_skill_file") {
        const auto s = skill(args.value("name").toString().trimmed());
        if (!s) {
            done({{"error", Words::tr("There's no skill called that.")}});
            return true;
        }
        if (name == u"use_skill") {
            QJsonArray files;
            QDirIterator it(s->folder, QDir::Files | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
            while (it.hasNext() && files.size() < 200) {
                const QString path = it.next();
                const QString relative = QDir(s->folder).relativeFilePath(path);
                if (relative != u"SKILL.md" && !relative.startsWith(u".git") && !QFileInfo(path).isSymLink())
                    files << relative;
            }
            done({{"name", s->name}, {"instructions", s->text}, {"files", files}});
            return true;
        }
        const QString path = HostTools::inside(s->folder, args.value("path").toString());
        QFile file(path);
        if (path.isEmpty() || QFileInfo(path).isSymLink() || !file.open(QIODevice::ReadOnly)) {
            done({{"error", Words::tr("That file isn't in the skill.")}});
            return true;
        }
        done({{"content", QString::fromUtf8(file.read(SkillFileLimit))}, {"truncated", file.size() > SkillFileLimit}});
        return true;
    }
    return false;
}

void HostServer::notesHttp(QTcpSocket *socket, const QByteArray &method, const QUrlQuery &query, const QJsonObject &json) {
    const QString bot = method == "GET" ? query.queryItemValue(QStringLiteral("name")) : json.value("name").toString();
    const auto b = m_store.bot(bot.isEmpty() ? defaultBot() : bot);
    if (!b)
        return respond(socket, 404, {{"detail", Words::tr("This Bot is gone.")}});
    if (method == "GET")
        return respond(socket, 200, {{"name", b->name}, {"notes", b->notes}, {"limit", NotesLimit}});
    if (method != "PUT")
        return respond(socket, 405, {{"detail", "Method not allowed"}});
    const QString notes = json.value("notes").toString();
    if (notes.size() > NotesLimit)
        return respond(socket, 400, {{"detail", Words::tr("Notes are %1 characters at most.").arg(NotesLimit)}});
    // Over what was shown only: a note the Bot saved since isn't lost.
    if (json.contains("base") && json.value("base").toString() != b->notes)
        return respond(socket, 409, {{"detail", Words::tr("The Bot changed its notes since you opened them. Look again.")}, {"notes", b->notes}});
    m_store.setBotNotes(b->name, notes);
    respond(socket, 200, {{"ok", true}});
}

void HostServer::skillsHttp(QTcpSocket *socket, const QByteArray &method, const QString &path, const QUrlQuery &query) {
    if (method != "GET")
        return respond(socket, 405, {{"detail", "Method not allowed"}});
    if (path == u"/api/skills") {
        QJsonArray rows;
        for (const Skill &s : skills())
            rows << QJsonObject{{"name", s.name}, {"description", s.description}, {"enabled", true}, {"provenance", "local"}};
        return respond(socket, 200, {{"skills", rows}});
    }
    if (path == u"/api/skills/content") {
        const auto s = skill(query.queryItemValue(QStringLiteral("name")));
        if (!s)
            return respond(socket, 404, {{"detail", Words::tr("There's no skill called that.")}});
        return respond(socket, 200, {{"name", s->name}, {"content", s->text}});
    }
    respond(socket, 404, {{"detail", "Not found"}});
}
