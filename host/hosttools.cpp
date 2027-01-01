// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "hosttools.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QNetworkReply>
#include <QProcess>
#include <QTimer>

namespace {
struct Words {
    Q_DECLARE_TR_FUNCTIONS(HostTools)
};
constexpr qint64 ReadLimit = 200 * 1024, OutputLimit = 20000;
QJsonObject tool(const QString &name, const QString &what, const QJsonObject &properties, const QJsonArray &required) {
    return {{"type", "function"},
            {"function", QJsonObject{{"name", name}, {"description", what},
                                     {"parameters", QJsonObject{{"type", "object"}, {"properties", properties}, {"required", required}}}}}};
}
QJsonObject text(const QString &what) { return {{"type", "string"}, {"description", what}}; }
QJsonObject failure(const QString &words) { return {{"error", words}}; }
} // namespace

namespace HostTools {

QJsonArray definitions() {
    return {tool(QStringLiteral("list_files"), QStringLiteral("List the files in a folder inside your own folder."),
                 {{"path", text(QStringLiteral("A folder, relative to your folder; \".\" for your folder itself."))}}, {"path"}),
            tool(QStringLiteral("read_file"), QStringLiteral("Read a text file inside your own folder."),
                 {{"path", text(QStringLiteral("The file, relative to your folder."))}}, {"path"}),
            tool(QStringLiteral("write_file"), QStringLiteral("Write a text file inside your own folder. The person is asked first."),
                 {{"path", text(QStringLiteral("The file, relative to your folder."))}, {"content", text(QStringLiteral("All of the file's text."))}},
                 {"path", "content"}),
            tool(QStringLiteral("run_command"), QStringLiteral("Run a shell command in your own folder. The person is asked first."),
                 {{"command", text(QStringLiteral("The command, as you would type it in bash."))}}, {"command"}),
            tool(QStringLiteral("fetch_url"), QStringLiteral("Fetch a web page's text over http or https. The person is asked first."),
                 {{"url", text(QStringLiteral("The page's address."))}}, {"url"}),
            tool(QStringLiteral("remember"), QStringLiteral("Keep a lasting fact about the person or the work in your notes, for every later chat."),
                 {{"text", text(QStringLiteral("The fact, in one line."))}}, {"text"}),
            tool(QStringLiteral("forget"), QStringLiteral("Take a note out of your notes, by its exact words."),
                 {{"text", text(QStringLiteral("The note's words, as they are in your notes."))}}, {"text"}),
            tool(QStringLiteral("use_skill"), QStringLiteral("Read one of your skills: its instructions and the list of its files."),
                 {{"name", text(QStringLiteral("The skill's name."))}}, {"name"}),
            tool(QStringLiteral("read_skill_file"), QStringLiteral("Read one file of a skill."),
                 {{"name", text(QStringLiteral("The skill's name."))}, {"path", text(QStringLiteral("The file, relative to the skill's folder."))}},
                 {"name", "path"}),
            tool(QStringLiteral("save_skill"), QStringLiteral("Write a new skill, or change one, so this kind of work goes the same way next time. "
                                                             "The person reads all of it and decides."),
                 {{"name", text(QStringLiteral("Small letters, numbers and single hyphens, up to 64 characters. A skill's own name changes that one."))},
                  {"description", text(QStringLiteral("What it does and when to use it, up to 1,024 characters."))},
                  {"instructions", text(QStringLiteral("All of the instructions, in Markdown; for a change, the whole new text."))}},
                 {"name", "description", "instructions"}),
            tool(QStringLiteral("save_tile"), QStringLiteral("Make a tile for the person's Tiles page, or replace one you made, as one "
                                                            "self-contained HTML page. It needs no permission. Returns the line to end your reply with."),
                 {{"name", text(QStringLiteral("The tile's name, in a few words; the same name replaces it."))},
                  {"html", text(QStringLiteral("The whole page."))}},
                 {"name", "html"}),
            tool(QStringLiteral("read_tile"), QStringLiteral("Read one of your tiles as it is now, to change it with save_tile. Without tile it lists your tiles."),
                 {{"tile", text(QStringLiteral("The tile's name."))}}, {}),
            tool(QStringLiteral("tasks_list"), QStringLiteral("List the tasks you share with the person, not done ones unless asked."),
                 {{"include_done", QJsonObject{{"type", "boolean"}, {"description", QStringLiteral("Also list done tasks.")}}}}, {}),
            tool(QStringLiteral("tasks_add"), QStringLiteral("Add a task to the list you share with the person, once they agree."),
                 {{"title", text(QStringLiteral("What to do, in a few words."))},
                  {"notes", text(QStringLiteral("More about it, if needed."))},
                  {"who", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"me", "bot"}},
                                      {"description", QStringLiteral("\"me\" for the person's task, \"bot\" for yours.")}}},
                  {"due", text(QStringLiteral("When it's due, as 2028-06-04 or 2028-06-04T17:00."))}},
                 {"title"}),
            tool(QStringLiteral("tasks_update"), QStringLiteral("Change one of your tasks: its status, a short note about it, its title, notes or due date."),
                 {{"id", text(QStringLiteral("The task's id, from tasks_list."))},
                  {"status", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"open", "working", "ready", "needs_you", "done"}}}},
                  {"status_note", text(QStringLiteral("A few words on where it stands, or the question for the person."))},
                  {"title", text(QStringLiteral("A new title."))},
                  {"notes", text(QStringLiteral("New notes."))},
                  {"due", text(QStringLiteral("A new due date."))}},
                 {"id"})};
}

QJsonArray anthropic(const QJsonArray &openai) {
    QJsonArray out;
    for (const QJsonValue &v : openai) {
        const QJsonObject f = v.toObject().value("function").toObject();
        out << QJsonObject{{"name", f.value("name")}, {"description", f.value("description")}, {"input_schema", f.value("parameters")}};
    }
    return out;
}

bool asks(const QString &name) { return name == u"write_file" || name == u"run_command" || name == u"fetch_url"; }

QString context(const QString &name, const QJsonObject &args) {
    if (name == u"remember" || name == u"forget")
        return args.value("text").toString().left(300);
    if (name == u"use_skill" || name == u"save_skill")
        return args.value("name").toString().left(300);
    if (name == u"tasks_add" || name == u"tasks_update")
        return (args.value("title").toString().isEmpty() ? args.value("status").toString() : args.value("title").toString()).left(300);
    if (name == u"tasks_list")
        return QString();
    if (name == u"save_tile" || name == u"read_tile")
        return (args.value("name").toString().isEmpty() ? args.value("tile").toString() : args.value("name").toString()).left(300);
    if (name == u"read_skill_file")
        return args.value("name").toString().left(100) + u'/' + args.value("path").toString().left(200);
    if (name == u"run_command")
        return args.value("command").toString().left(300);
    if (name == u"fetch_url")
        return args.value("url").toString().left(300);
    return args.value("path").toString().left(300);
}

QJsonObject request(const QString &name, const QJsonObject &args) {
    if (name == u"write_file")
        return {{"command", Words::tr("Write %1").arg(args.value("path").toString().left(200))},
                {"description", Words::tr("Saves %n characters in its folder", "", int(args.value("content").toString().size()))}};
    if (name == u"fetch_url")
        return {{"command", args.value("url").toString().left(500)}, {"description", Words::tr("Fetches this page")}};
    return {{"command", args.value("command").toString().left(2000)}, {"description", Words::tr("Runs in its folder")}};
}

QString inside(const QString &folder, const QString &path) {
    const QString root = QDir(folder).canonicalPath();
    if (root.isEmpty() || path.contains(QChar(0)))
        return {};
    const QString wanted = QDir::cleanPath(QDir::isAbsolutePath(path) ? path : root + u'/' + path);
    if (wanted != root && !wanted.startsWith(root + u'/'))
        return {};
    // A link out of the folder doesn't count as inside it.
    QString probe = wanted;
    while (!QFileInfo::exists(probe) && probe != root)
        probe = QFileInfo(probe).path();
    const QString real = QFileInfo(probe).canonicalFilePath();
    if (real != root && !real.startsWith(root + u'/'))
        return {};
    return wanted;
}

void run(QNetworkAccessManager *network, const QString &folder, const QString &name, const QJsonObject &args, QObject *owner,
         std::function<void(const QJsonObject &)> done) {
    QDir().mkpath(folder);
    QFile::setPermissions(folder, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    if (name == u"list_files" || name == u"read_file" || name == u"write_file") {
        const QString path = inside(folder, args.value("path").toString());
        if (path.isEmpty())
            return done(failure(Words::tr("That path is outside your folder, so it wasn't used.")));
        if (name == u"list_files") {
            QJsonArray entries;
            const QFileInfoList list = QDir(path).entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden, QDir::Name);
            for (const QFileInfo &f : list.mid(0, 500))
                entries << QJsonObject{{"name", f.fileName()}, {"kind", f.isDir() ? "folder" : "file"}, {"size", f.size()}};
            return done(QFileInfo(path).isDir() ? QJsonObject{{"entries", entries}} : failure(Words::tr("There is no folder there.")));
        }
        QFile file(path);
        if (name == u"read_file") {
            if (!file.open(QIODevice::ReadOnly))
                return done(failure(Words::tr("Couldn't read that file.")));
            const QByteArray data = file.read(ReadLimit + 1);
            return done({{"content", QString::fromUtf8(data.left(ReadLimit))}, {"truncated", data.size() > ReadLimit}});
        }
        QDir().mkpath(QFileInfo(path).path());
        const QByteArray data = args.value("content").toString().toUtf8();
        if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate) || file.write(data) != data.size())
            return done(failure(Words::tr("Couldn't write that file.")));
        return done({{"success", true}, {"bytes", data.size()}});
    }
    if (name == u"run_command") {
        auto *process = new QProcess(owner);
        process->setWorkingDirectory(folder);
        process->setProcessChannelMode(QProcess::SeparateChannels);
        auto *clock = new QTimer(process);
        clock->setSingleShot(true);
        QObject::connect(clock, &QTimer::timeout, process, [process] { process->kill(); });
        QObject::connect(process, &QProcess::finished, process, [process, done](int code, QProcess::ExitStatus status) {
            const QString out = QString::fromUtf8(process->readAllStandardOutput()), err = QString::fromUtf8(process->readAllStandardError());
            QJsonObject result{{"stdout", out.right(OutputLimit)}, {"stderr", err.right(OutputLimit)}, {"exit_code", code}};
            if (status == QProcess::CrashExit)
                result.insert("error", Words::tr("The command was stopped after two minutes, or it crashed."));
            process->deleteLater();
            done(result);
        });
        QObject::connect(process, &QProcess::errorOccurred, process, [process, done](QProcess::ProcessError e) {
            if (e == QProcess::FailedToStart) {
                process->deleteLater();
                done(failure(Words::tr("Couldn't start bash.")));
            }
        });
        clock->start(120000);
        process->start(QStringLiteral("bash"), {QStringLiteral("-lc"), args.value("command").toString()});
        return;
    }
    if (name == u"fetch_url") {
        const QUrl url(args.value("url").toString());
        if (!url.isValid() || (url.scheme() != u"https" && url.scheme() != u"http") || url.host().isEmpty())
            return done(failure(Words::tr("Only http and https addresses can be fetched.")));
        QNetworkRequest request(url);
        request.setTransferTimeout(30000);
        request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
        QNetworkReply *reply = network->get(request);
        QObject::connect(reply, &QNetworkReply::readyRead, reply, [reply] {
            if (reply->bytesAvailable() > ReadLimit * 2)
                reply->abort();
        });
        QObject::connect(reply, &QNetworkReply::finished, owner, [reply, done] {
            reply->deleteLater();
            const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            const QByteArray body = reply->readAll();
            if (status == 0)
                return done(failure(Words::tr("The page didn't answer.")));
            done({{"status", status}, {"content_type", reply->header(QNetworkRequest::ContentTypeHeader).toString()},
                  {"text", QString::fromUtf8(body.left(ReadLimit))}, {"truncated", body.size() > ReadLimit}});
        });
        return;
    }
    done(failure(Words::tr("There is no tool called %1.").arg(name)));
}

} // namespace HostTools
