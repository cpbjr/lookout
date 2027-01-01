// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "steps.h"
#include "shopping.h"
#include "travel.h"
#include "drafts.h"
#include "asks.h"

#include <QHash>
#include <QJsonDocument>
#include <QObject>
#include <QRegularExpression>
#include <QSet>
#include <QUrl>
#include <QVariantMap>

#include "transcript.h"

namespace Steps {
namespace {

constexpr int MaxOutput = 16000; // what a step's details show; the gateway keeps the rest
constexpr int MaxArgs = 4096;

enum Category { Edit, Explore, Search, Read, Browse, Interact, Analyze, Run, Delegate, Other };

const QSet<QString> &fileEdits() {
    static const QSet<QString> names{"edit_file", "patch", "write_file"};
    return names;
}

Category categoryOf(const QString &name) {
    if (fileEdits().contains(name))
        return Edit;
    if (name == QLatin1String("browser_navigate"))
        return Browse;
    if (name == QLatin1String("delegate_task"))
        return Delegate;
    if (name == QLatin1String("terminal") || name == QLatin1String("execute_code"))
        return Run;
    if (name == QLatin1String("read_file") || name == QLatin1String("search_files") || name == QLatin1String("list_files"))
        return Explore;
    if (name == QLatin1String("web_search") || name == QLatin1String("session_search_recall"))
        return Search;
    if (name == QLatin1String("vision_analyze"))
        return Analyze;
    if (name == QLatin1String("web_extract"))
        return Read;
    return name.startsWith(QLatin1String("browser_")) ? Interact : Other;
}

QString firstString(const QJsonObject &args, std::initializer_list<const char *> keys) {
    for (const char *key : keys) {
        const QJsonValue value = args.value(QLatin1String(key));
        if (value.isString() && !value.toString().trimmed().isEmpty())
            return value.toString().trimmed();
        if (value.isArray() && value.toArray().first().isString())
            return value.toArray().first().toString().trimmed();
    }
    return {};
}

QString compact(const QString &value, int max) {
    QString line = value.simplified();
    if (line.size() > max)
        line = line.left(max - 1) + QChar(0x2026);
    return line;
}

QString basename(const QString &path) {
    QString normal = path;
    normal.replace(QLatin1Char('\\'), QLatin1Char('/'));
    const QStringList pieces = normal.split(QLatin1Char('/'), Qt::SkipEmptyParts);
    return pieces.isEmpty() ? normal.trimmed() : pieces.last();
}

QString firstUrl(const QJsonValue &value) {
    static const QRegularExpression url(QStringLiteral("https?://[^\\s'\"<>)\\]]+"), QRegularExpression::CaseInsensitiveOption);
    if (value.isString()) {
        const QRegularExpressionMatch match = url.match(value.toString());
        return match.hasMatch() ? match.captured() : QString();
    }
    if (value.isArray()) {
        for (const QJsonValue &item : value.toArray())
            if (const QString found = firstUrl(item); !found.isEmpty())
                return found;
    }
    if (value.isObject()) {
        const QJsonObject object = value.toObject();
        for (auto it = object.begin(); it != object.end(); ++it) // QJsonObject keeps its keys sorted
            if (const QString found = firstUrl(it.value()); !found.isEmpty())
                return found;
    }
    return {};
}

QString host(const QString &address) {
    const QUrl url(address);
    if (!url.isValid() || url.host().isEmpty())
        return address;
    const QString path = url.path();
    return url.host() + (path.isEmpty() || path == QLatin1String("/") ? QString() : path);
}

QString target(const QJsonObject &tool) {
    const QJsonObject args = tool.value("args").toObject();
    switch (categoryOf(tool.value("name").toString())) {
    case Run:
        return shellTitle(firstString(args, {"command", "code"}));
    case Search: {
        const QString query = firstString(args, {"query", "search_term"});
        return query.isEmpty() ? QString() : QStringLiteral("“%1”").arg(compact(query, 48));
    }
    case Read:
    case Browse:
        return host(firstUrl(args));
    case Delegate:
        return compact(firstString(args, {"goal"}), 60);
    case Interact:
        return {};
    default: {
        const QString path = firstString(args, {"path", "file_path", "file", "filepath", "target_file"});
        return path.isEmpty() ? compact(firstString(args, {"query", "url"}), 60) : basename(path);
    }
    }
}

QString clause(Category category, int count, const QString &named, bool live) {
    if (!named.isEmpty()) {
        switch (category) {
        case Edit: return (live ? QObject::tr("Editing %1") : QObject::tr("Edited %1")).arg(named);
        case Explore: return (live ? QObject::tr("Exploring %1") : QObject::tr("Explored %1")).arg(named);
        case Search: return (live ? QObject::tr("Searching %1") : QObject::tr("Searched %1")).arg(named);
        case Read: return (live ? QObject::tr("Reading %1") : QObject::tr("Read %1")).arg(named);
        case Browse: return (live ? QObject::tr("Opening %1") : QObject::tr("Opened %1")).arg(named);
        case Analyze: return (live ? QObject::tr("Analyzing %1") : QObject::tr("Analyzed %1")).arg(named);
        case Run: return (live ? QObject::tr("Running %1") : QObject::tr("Ran %1")).arg(named);
        case Delegate: return (live ? QObject::tr("Delegating %1") : QObject::tr("Delegated %1")).arg(named);
        case Interact:
        case Other: return (live ? QObject::tr("Using %1") : QObject::tr("Used %1")).arg(named);
        }
    }
    switch (category) {
    case Edit: return live ? QObject::tr("Editing %n files", nullptr, count) : QObject::tr("Edited %n files", nullptr, count);
    case Explore: return live ? QObject::tr("Exploring %n files", nullptr, count) : QObject::tr("Explored %n files", nullptr, count);
    case Search: return live ? QObject::tr("Searching %n queries", nullptr, count) : QObject::tr("Searched %n queries", nullptr, count);
    case Read: return live ? QObject::tr("Reading %n pages", nullptr, count) : QObject::tr("Read %n pages", nullptr, count);
    case Browse: return live ? QObject::tr("Opening %n pages", nullptr, count) : QObject::tr("Opened %n pages", nullptr, count);
    case Interact:
        return live ? QObject::tr("Performing %n browser actions", nullptr, count)
                    : QObject::tr("Performed %n browser actions", nullptr, count);
    case Analyze: return live ? QObject::tr("Analyzing %n images", nullptr, count) : QObject::tr("Analyzed %n images", nullptr, count);
    case Run: return live ? QObject::tr("Running %n commands", nullptr, count) : QObject::tr("Ran %n commands", nullptr, count);
    case Delegate: return live ? QObject::tr("Delegating %n tasks", nullptr, count) : QObject::tr("Delegated %n tasks", nullptr, count);
    case Other: return live ? QObject::tr("Using %n tools", nullptr, count) : QObject::tr("Used %n tools", nullptr, count);
    }
    return {};
}

QString skillTitle(const QJsonObject &tool, bool live) {
    const QString name = tool.value("name").toString();
    const bool running = live && tool.value("status").toString() == QLatin1String("running");
    if (name == QLatin1String("skills_list"))
        return running ? QObject::tr("Listing skills") : QObject::tr("Listed skills");
    const QString skill = firstString(tool.value("args").toObject(), {"name"});
    if (name != QLatin1String("skill_view") || skill.isEmpty())
        return {};
    return (running ? QObject::tr("Loading skill %1") : QObject::tr("Loaded skill %1")).arg(skill);
}

QString lowerFirst(const QString &text) {
    return text.isEmpty() ? text : text.left(1).toLower() + text.mid(1);
}

QString truncated(const QString &text) {
    return text.size() > MaxOutput ? text.left(MaxOutput) + QChar(0x2026) : text;
}

QString pretty(const QJsonValue &value) {
    const QJsonDocument document = value.isArray() ? QJsonDocument(value.toArray()) : QJsonDocument(value.toObject());
    return QString::fromUtf8(document.toJson(QJsonDocument::Indented)).trimmed();
}

QJsonObject projectArgs(const QJsonValue &value, const QString &name = {}) {
    QJsonObject args = value.toObject();
    const qsizetype size = QJsonDocument(args).toJson(QJsonDocument::Compact).size();
    // A shopping card's arguments are kept whole: the card draws them.
    if (size <= MaxArgs || ((Shopping::isTool(name) || Travel::isTool(name) || name == Drafts::Tool || name == Asks::Tool) && size <= Shopping::MaxArgsBytes))
        return args;
    // Too big to keep whole: the keys a step's title and details read, each cut short.
    QJsonObject kept;
    for (const char *key : {"command", "code", "path", "file_path", "file", "filepath", "target_file", "query",
                            "search_term", "url", "urls", "goal", "name"}) {
        const QJsonValue item = args.value(QLatin1String(key));
        if (item.isString())
            kept.insert(QLatin1String(key), item.toString().left(2000));
        else if (item.isArray() && item.toArray().first().isString())
            kept.insert(QLatin1String(key), QJsonArray{item.toArray().first().toString().left(2000)});
    }
    return kept;
}

QJsonObject parseArgs(const QJsonValue &value) {
    if (value.isObject())
        return value.toObject();
    if (value.isString())
        return QJsonDocument::fromJson(value.toString().toUtf8()).object();
    return {};
}

// Puts a result's output, error and exit code on the step, and whether it failed: a false success or
// ok, or an error message, unless success or ok is true (spec 03, §8.3).
void applyResult(QJsonObject &step, const QJsonValue &result) {
    bool failed = false;
    if (result.isObject()) {
        const QJsonObject object = result.toObject();
        QString output;
        for (const char *key : {"stdout", "output", "content", "text", "result", "message"}) {
            const QJsonValue value = object.value(QLatin1String(key));
            if (value.isString() && !value.toString().isEmpty()) {
                output = value.toString();
                break;
            }
        }
        const bool fine = object.value("success").toBool(false) || object.value("ok").toBool(false);
        const QString error = object.value("error").isString() ? object.value("error").toString() : QString();
        failed = !fine && (object.value("success") == QJsonValue(false) || object.value("ok") == QJsonValue(false)
                           || !error.trimmed().isEmpty());
        if (output.isEmpty() && !object.contains("stdout") && !object.contains("stderr") && error.isEmpty())
            output = pretty(object);
        if (!output.isEmpty())
            step.insert("output", truncated(output));
        if (const QString stderrText = object.value("stderr").toString(); !stderrText.trimmed().isEmpty())
            step.insert("stderr", truncated(stderrText));
        if (!error.trimmed().isEmpty())
            step.insert("error", truncated(error));
        for (const char *key : {"exit_code", "returncode"})
            if (object.value(QLatin1String(key)).isDouble()) {
                step.insert("exit", object.value(QLatin1String(key)).toInt());
                break;
            }
        if (const QString diff = object.value("inline_diff").toString(object.value("diff").toString()); !diff.isEmpty())
            step.insert("diff", truncated(diff));
    } else if (result.isString()) {
        if (!result.toString().isEmpty())
            step.insert("output", truncated(result.toString()));
    } else if (result.isArray()) {
        step.insert("output", truncated(pretty(result)));
    }
    step.insert("status", failed ? QStringLiteral("failed") : QStringLiteral("done"));
}

// A diff as the gateway prints it, without its colours and its "review diff" banner.
QString cleanDiff(const QString &diff) {
    static const QRegularExpression ansi(QStringLiteral("\\x1b\\[[0-9;]*[A-Za-z]"));
    QString text = diff;
    text.remove(ansi);
    QStringList lines = text.split(QLatin1Char('\n'));
    while (!lines.isEmpty() && (lines.first().trimmed().isEmpty() || lines.first().contains(QStringLiteral("review diff"))))
        lines.removeFirst();
    return lines.join(QLatin1Char('\n')).trimmed();
}

QVariantMap section(const QString &label, const QString &text, bool code) {
    return {{"label", label}, {"text", text}, {"code", code}};
}

QVariantMap stepView(const QJsonObject &tool, bool live) {
    const QString name = tool.value("name").toString();
    const QString status = tool.value("status").toString();
    const bool running = live && status == QLatin1String("running");
    QVariantList sections;
    const QJsonObject args = tool.value("args").toObject();
    if (const QString diff = cleanDiff(tool.value("diff").toString()); !diff.isEmpty())
        sections.append(section(QObject::tr("Changes"), diff, true));
    if (categoryOf(name) == Run) {
        if (const QString command = firstString(args, {"command", "code"}); !command.isEmpty())
            sections.append(section(QObject::tr("Command"), command, true));
    } else if (!args.isEmpty() && !fileEdits().contains(name)) {
        sections.append(section(QObject::tr("Input"), pretty(args), true));
    }
    if (const QString output = tool.value("output").toString(); !output.isEmpty())
        sections.append(section(QObject::tr("Output"), output, true));
    if (const QString errors = tool.value("stderr").toString(); !errors.isEmpty())
        sections.append(section(QObject::tr("Error output"), errors, true));
    if (const QString error = tool.value("error").toString(); !error.isEmpty())
        sections.append(section(QObject::tr("Error"), error, false));
    if (tool.contains("exit") && tool.value("exit").toInt() != 0)
        sections.append(section(QObject::tr("Exit code"), QString::number(tool.value("exit").toInt()), false));
    // A step's own row names what it worked on, a finished command too; Failed is its own mark.
    QString title = skillTitle(tool, live);
    if (title.isEmpty()) {
        const Category category = categoryOf(name);
        title = clause(category, 1, category == Interact ? QString() : target(tool), running);
    }
    return {{"title", title}, {"running", running}, {"failed", status == QLatin1String("failed")},
            {"sections", sections}, {"name", name}};
}

QString withDuration(const QString &title, const QList<QJsonObject> &tools) {
    double total = 0;
    for (const QJsonObject &tool : tools) {
        if (!tool.contains("duration"))
            return title;
        total += tool.value("duration").toDouble();
    }
    if (total < 1)
        return title;
    return QObject::tr("%1 · %2 s").arg(title).arg(qRound(total));
}

QVariantMap runView(const QList<QJsonObject> &tools, bool live) {
    bool running = false, failed = false;
    QVariantList steps;
    for (const QJsonObject &tool : tools) {
        running = running || (live && tool.value("status").toString() == QLatin1String("running"));
        failed = failed || tool.value("status").toString() == QLatin1String("failed");
        steps.append(stepView(tool, live));
    }
    const QString title = summarize(tools, running);
    QVariantList calls;
    for (const QJsonObject &tool : tools)
        calls.append(QVariantMap{{"name", tool.value("name").toString()}, {"args", tool.value("args").toVariant()},
                                 {"running", live && tool.value("status").toString() == QLatin1String("running")},
                                 {"failed", tool.value("status").toString() == QLatin1String("failed")},
                                 {"exit", tool.contains("exit") ? tool.value("exit").toVariant() : QVariant()}});
    return {{"kind", "run"}, {"title", running ? title : withDuration(title, tools)}, {"running", running},
            {"failed", failed}, {"steps", steps}, {"calls", calls}};
}

QVariantMap thoughtView(const QJsonObject &step, bool live) {
    const bool running = live && step.value("live").toBool();
    QString title;
    if (running)
        title = QObject::tr("Thinking");
    else if (!step.contains("seconds"))
        title = QObject::tr("Thought");
    else if (step.value("seconds").toDouble() < 1)
        title = QObject::tr("Thought briefly");
    else
        title = QObject::tr("Thought for %1 s").arg(qRound(step.value("seconds").toDouble()));
    return {{"kind", "thought"}, {"title", title}, {"text", step.value("text").toString().trimmed()}, {"running", running}};
}

} // namespace

bool standsAlone(const QString &name) {
    static const QSet<QString> cards{"clarify", "delegate_task", "image_generate", "manage_catalog", "manage_connections"};
    return fileEdits().contains(name) || cards.contains(name);
}

bool hidden(const QJsonObject &step) {
    static const QSet<QString> silent{"react_to_message", "todo", "todo_list"};
    return step.value("type").toString() == QLatin1String("tool") && silent.contains(step.value("name").toString())
        && step.value("status").toString() != QLatin1String("failed");
}

QJsonObject started(const QJsonObject &payload, int at) {
    QJsonObject args = parseArgs(payload.value("args"));
    // Some gateways send only a preview line; it stands in for the command or path.
    if (args.isEmpty() && payload.value("context").isString()) {
        const QString name = payload.value("name").toString();
        const QString key = categoryOf(name) == Run ? QStringLiteral("command") : QStringLiteral("path");
        args.insert(key, payload.value("context").toString());
    }
    return {{"type", "tool"}, {"at", at}, {"id", payload.value("tool_id").toString()},
            {"name", payload.value("name").toString(QStringLiteral("tool"))}, {"args", projectArgs(args, payload.value("name").toString())},
            {"status", "running"}};
}

void completed(QJsonObject &step, const QJsonObject &payload) {
    if (const QJsonObject args = parseArgs(payload.value("args")); !args.isEmpty())
        step.insert("args", projectArgs(args, step.value("name").toString()));
    applyResult(step, payload.value("result"));
    if (payload.value("duration_s").isDouble())
        step.insert("duration", payload.value("duration_s").toDouble());
    if (const QString diff = payload.value("inline_diff").toString(); !diff.isEmpty())
        step.insert("diff", truncated(diff));
}

QJsonObject stored(const QJsonObject &call, int at) {
    const QJsonObject function = call.value("function").toObject();
    QString name = call.value("name").toString();
    for (const QString &other : {call.value("tool_name").toString(), function.value("name").toString()})
        if (name.isEmpty())
            name = other;
    QJsonObject args = parseArgs(function.value("arguments"));
    for (const char *key : {"arguments", "args", "input"})
        if (args.isEmpty())
            args = parseArgs(call.value(QLatin1String(key)));
    QString id = call.value("id").toString();
    if (id.isEmpty())
        id = call.value("tool_call_id").toString();
    // No result yet: if none comes, the turn stopped before the tool answered, and the step reads done.
    return {{"type", "tool"}, {"at", at}, {"id", id}, {"name", name.isEmpty() ? QStringLiteral("tool") : name},
            {"args", projectArgs(args, name)}, {"status", "pending"}};
}

void storedResult(QJsonObject &step, const QJsonObject &row) {
    const QJsonValue content = row.value("content");
    QJsonValue result = content;
    if (content.isString()) {
        QJsonParseError error{};
        const QJsonDocument parsed = QJsonDocument::fromJson(content.toString().toUtf8(), &error);
        if (error.error == QJsonParseError::NoError && !parsed.isNull())
            result = parsed.isObject() ? QJsonValue(parsed.object()) : QJsonValue(parsed.array());
    }
    applyResult(step, result);
    QJsonValue meta = row.value("display_metadata");
    if (meta.isString())
        meta = QJsonDocument::fromJson(meta.toString().toUtf8()).object();
    const QJsonObject metadata = meta.toObject().value("tool_result_metadata").toObject();
    if (const QString diff = metadata.value("inline_diff").toString(); !diff.isEmpty())
        step.insert("diff", truncated(diff));
    if (const QString error = metadata.value("error").toString(); !error.isEmpty()) {
        step.insert("error", truncated(error));
        step.insert("status", "failed");
    }
}

QJsonObject thought(const QString &text, int at, bool live) {
    return {{"type", "thought"}, {"at", at}, {"text", text}, {"live", live}};
}

QJsonObject withoutOutput(const QJsonObject &step) {
    QJsonObject kept = step;
    for (const char *key : {"output", "stderr", "error", "diff"})
        kept.remove(QLatin1String(key));
    return kept;
}

QString shellTitle(const QString &command) {
    static const QSet<QString> setup{"cd", "pushd", "popd", "export", "set", "unset", "source", ".", "true", "false", ":"};
    static const QRegularExpression tail(QStringLiteral("\\s*\\|\\s*(head|tail|wc|sort|uniq)\\b.*$"));
    static const QRegularExpression redirect(QStringLiteral("\\s+\\d*(>>?|<)\\s*\\S+|\\s+\\d*[<>]&\\d+"));
    const QString original = command.trimmed();
    if (original.isEmpty())
        return {};
    // Split on && || ; and newlines outside quotes.
    QStringList segments;
    QString current;
    QChar quote;
    for (int i = 0; i < original.size(); ++i) {
        const QChar c = original.at(i);
        if (!quote.isNull()) {
            current += c;
            if (c == quote && original.at(i - 1) != QLatin1Char('\\'))
                quote = QChar();
            continue;
        }
        if (c == QLatin1Char('"') || c == QLatin1Char('\'')) {
            quote = c;
            current += c;
        } else if (i + 1 < original.size() && ((c == '&' && original.at(i + 1) == '&') || (c == '|' && original.at(i + 1) == '|'))) {
            segments << current;
            current.clear();
            ++i;
        } else if (c == ';' || c == '\n') {
            segments << current;
            current.clear();
        } else {
            current += c;
        }
    }
    segments << current;
    QStringList core;
    for (QString segment : std::as_const(segments)) {
        segment.remove(tail);
        segment.remove(redirect);
        segment = segment.trimmed();
        const QString head = basename(segment.section(QLatin1Char(' '), 0, 0));
        if (!segment.isEmpty() && (segments.size() == 1 || !setup.contains(head)))
            core << segment;
    }
    if (core.isEmpty())
        return original;
    if (core.size() == 1)
        return core.first();
    return QObject::tr("%1 + %n more commands", nullptr, int(core.size()) - 1).arg(core.first());
}

QString summarize(const QList<QJsonObject> &tools, bool live) {
    QString runningName;
    if (live) {
        for (const QJsonObject &tool : tools)
            if (tool.value("status").toString() == QLatin1String("running")) {
                runningName = tool.value("name").toString();
                break;
            }
        if (runningName.isEmpty() && !tools.isEmpty())
            runningName = tools.last().value("name").toString();
    }
    const int liveCategory = runningName.isEmpty() ? -1 : categoryOf(runningName);
    QStringList clauses;
    QHash<int, QList<QJsonObject>> groups;
    QList<int> clauseOf; // for each clause: the category it stands for, or -1 for a fixed title
    for (const QJsonObject &tool : tools) {
        if (const QString skill = skillTitle(tool, live); !skill.isEmpty()) {
            clauses << skill;
            clauseOf << -1;
            continue;
        }
        const Category category = categoryOf(tool.value("name").toString());
        if (!groups.contains(category)) {
            clauses << QString();
            clauseOf << category;
        }
        groups[category].append(tool);
    }
    for (int i = 0; i < clauses.size(); ++i) {
        if (clauseOf.at(i) < 0)
            continue;
        const Category category = Category(clauseOf.at(i));
        const QList<QJsonObject> &group = groups.value(category);
        int count = 0;
        if (category == Edit) {
            QSet<QString> paths;
            for (int j = 0; j < group.size(); ++j) {
                const QString path = firstString(group.at(j).value("args").toObject(), {"path", "file_path", "file", "filepath", "target_file"});
                paths.insert(path.isEmpty() ? QStringLiteral("|%1").arg(j) : path);
            }
            count = int(paths.size());
        } else {
            for (const QJsonObject &tool : group) {
                const QJsonArray urls = tool.value("args").toObject().value("urls").toArray();
                count += tool.value("name").toString() == QLatin1String("web_extract") && !urls.isEmpty() ? int(urls.size()) : 1;
            }
        }
        const bool present = category == liveCategory;
        QString named = count == 1 && category != Interact ? target(group.first()) : QString();
        // A finished command reads by its count: the command itself is in the step's details.
        if (category == Run && !present)
            named.clear();
        clauses[i] = clause(category, count, named, present);
    }
    int failed = 0;
    for (const QJsonObject &tool : tools)
        failed += tool.value("status").toString() == QLatin1String("failed");
    if (failed > 0)
        clauses << QObject::tr("%n tool calls failed", nullptr, failed);
    for (int i = 1; i < clauses.size(); ++i)
        clauses[i] = lowerFirst(clauses.at(i));
    return clauses.join(QStringLiteral(", "));
}

QVariantList parts(const QString &text, const QJsonArray &steps, bool live) {
    QVariantList result;
    bool any = false;
    for (const QJsonValue &value : steps)
        if (!hidden(value.toObject()))
            any = true;
    if (!any)
        return result;
    int position = 0;
    QList<QJsonObject> run;
    const auto flushRun = [&] {
        if (!run.isEmpty())
            result.append(runView(run, live));
        run.clear();
    };
    const auto addText = [&](int until) {
        const QString piece = text.mid(position, until - position);
        if (!piece.trimmed().isEmpty()) {
            flushRun();
            result.append(QVariantMap{{"kind", "text"}, {"text", piece.trimmed()},
                                      {"markdown", Transcript::prepareMarkdown(piece.trimmed())}});
        }
        position = until;
    };
    for (const QJsonValue &value : steps) {
        const QJsonObject step = value.toObject();
        addText(qBound(position, step.value("at").toInt(), int(text.size())));
        if (hidden(step))
            continue;
        if (step.value("type").toString() == QLatin1String("thought")) {
            if (step.value("text").toString().trimmed().isEmpty() && !(live && step.value("live").toBool()))
                continue;
            flushRun();
            result.append(thoughtView(step, live));
        } else if (const QString name = step.value("name").toString(); step.value("status").toString() != QLatin1String("failed")
                   && (name == Shopping::ProductsTool ? bool(Shopping::products(step.value("args").toObject()))
                       : name == Shopping::OrderTool  ? bool(Shopping::order(step.value("args").toObject()))
                       : name == Travel::FlightsTool  ? bool(Travel::flights(step.value("args").toObject()))
                       : name == Travel::HotelsTool   ? bool(Travel::hotels(step.value("args").toObject()))
                       : name == Drafts::Tool         ? bool(Drafts::draft(step.value("args").toObject()))
                       : name == Asks::Tool           ? bool(Asks::parse(step.value("args").toObject()))
                                                      : false)) {
            // A shopping or travel card (spec 3x-shopping, HQ's TravelCards): drawn with what the person has answered.
            flushRun();
            result.append(QVariantMap{{"kind", "shopping"}, {"tool", name}, {"callId", step.value("id").toString()},
                                      {"args", step.value("args").toObject().toVariantMap()}});
        } else if (standsAlone(step.value("name").toString())) {
            flushRun();
            run.append(step);
            flushRun();
        } else {
            run.append(step);
        }
    }
    addText(int(text.size()));
    flushRun();
    return result;
}


// ---- Tool Call Style (spec 1x-activity, §10) -----------------------------------------------------------------
namespace {
const QHash<QString, QString> &lineEmoji() {
    static const QHash<QString, QString> all{
        {"terminal", "💻"}, {"execute_code", "🐍"}, {"process_manage", "⚙️"}, {"read_terminal", "🖥️"}, {"close_terminal", "🖥️"},
        {"read_file", "📖"}, {"write_file", "✍️"}, {"patch", "🔧"}, {"search_files", "🔎"}, {"web_search", "🔍"}, {"web_extract", "📄"},
        {"x_search", "🐦"}, {"browser_navigate", "🌐"}, {"browser_snapshot", "📸"}, {"browser_click", "👆"}, {"browser_type", "⌨️"},
        {"browser_press", "⌨️"}, {"browser_scroll", "📜"}, {"browser_back", "◀️"}, {"browser_get_images", "🖼️"}, {"browser_vision", "👁️"},
        {"browser_console", "🖥️"}, {"browser_exec", "🌐"}, {"browser_cdp", "🧪"}, {"browser_dialog", "💬"}, {"image_generate", "🎨"},
        {"video_generate", "🎬"}, {"video_analyze", "🎬"}, {"vision_analyze", "👁️"}, {"desktop_preview", "🖼️"}, {"skill_view", "📚"},
        {"skills_list", "📚"}, {"skill_manage", "📝"}, {"delegate_task", "🔀"}, {"cronjob_manage", "⏰"}, {"clarify", "❓"}, {"memory", "🧠"},
        {"todo_list", "📋"}, {"todo", "📋"}, {"react_to_message", "💛"}, {"message_agent", "💬"}, {"tool_describe", "📖"},
        {"hermes_tool_search", "🔎"}};
    return all;
}
const QHash<QString, QString> &lineVerb() {
    static const QHash<QString, QString> all{
        {"web_search", "Searching the web"}, {"web_extract", "Reading"}, {"browser_navigate", "Browsing"}, {"browser_click", "Clicking"},
        {"browser_type", "Typing"}, {"read_file", "Reading"}, {"write_file", "Writing"}, {"patch", "Editing"}, {"search_files", "Searching files"},
        {"terminal", "Running"}, {"execute_code", "Running code"}, {"image_generate", "Generating image"}, {"video_generate", "Generating video"},
        {"text_to_speech", "Generating speech"}, {"vision_analyze", "Looking at the image"}, {"session_search", "Searching past sessions"},
        {"skill_view", "Reading skill"}, {"skills_list", "Listing skills"}, {"skill_manage", "Updating skill"}, {"delegate_task", "Delegating"},
        {"cronjob_manage", "Scheduling"}, {"clarify", "Asking"}, {"memory", "Updating memory"}, {"todo_list", "Updating tasks"},
        {"message_agent", "Messaging"}, {"tool_describe", "Checking tool instructions"}, {"hermes_tool_search", "Finding the right tool"}};
    return all;
}
const QHash<QString, QString> &linePrimary() {
    static const QHash<QString, QString> all{
        {"terminal", "command"}, {"web_search", "query"}, {"web_extract", "urls"}, {"read_file", "path"}, {"write_file", "path"}, {"patch", "path"},
        {"search_files", "pattern"}, {"browser_navigate", "url"}, {"browser_click", "ref"}, {"browser_type", "text"}, {"image_generate", "prompt"},
        {"text_to_speech", "text"}, {"vision_analyze", "question"}, {"skill_view", "name"}, {"skills_list", "category"}, {"cronjob_manage", "action"},
        {"execute_code", "code"}, {"browser_exec", "code"}, {"delegate_task", "goal"}, {"skill_manage", "name"}, {"message_agent", "target"}};
    return all;
}

QString oneLine(const QString &value) { return value.simplified(); }

// JavaScript's String(value), for the plain values a line shows.
std::optional<QString> scalar(const QJsonValue &value) {
    if (value.isString())
        return value.toString();
    if (value.isBool())
        return value.toBool() ? QStringLiteral("true") : QStringLiteral("false");
    if (value.isDouble()) {
        const double n = value.toDouble();
        return n == std::floor(n) && std::abs(n) < 1e15 ? QString::number(qint64(n)) : QString::number(n, 'g', 15);
    }
    return std::nullopt;
}

QString preview(const QString &tool, const QJsonObject &args) {
    if (tool == u"delegate_task" && args.value("tasks").isArray() && !args.value("tasks").toArray().isEmpty()) {
        const QJsonArray tasks = args.value("tasks").toArray();
        if (tasks.size() == 1)
            return oneLine(scalar(tasks.at(0).toObject().value("goal")).value_or(QString()));
        return QStringLiteral("%1 tasks").arg(tasks.size());
    }
    QString key = linePrimary().value(tool);
    if (key.isEmpty())
        for (const char *fallback : {"query", "text", "command", "path", "name", "prompt", "code", "goal"})
            if (args.contains(QLatin1String(fallback))) {
                key = QLatin1String(fallback);
                break;
            }
    if (key.isEmpty() || !args.contains(key))
        return {};
    QJsonValue value = args.value(key);
    if (value.isArray()) {
        if (value.toArray().isEmpty())
            return {};
        value = value.toArray().at(0);
    }
    const auto raw = scalar(value);
    if (!raw)
        return {};
    QString text = oneLine(*raw);
    if (tool == u"read_file" || tool == u"write_file" || tool == u"patch") {
        QString path = QString(text).replace(u'\\', u'/');
        while (path.endsWith(u'/'))
            path.chop(1);
        const QString last = path.section(u'/', -1);
        return last.isEmpty() ? text : last;
    }
    if (tool == u"browser_navigate" || tool == u"web_extract") {
        static const QRegularExpression scheme(QStringLiteral("^https?://(?:www\\.)?"), QRegularExpression::CaseInsensitiveOption);
        text.remove(scheme);
        if (text.endsWith(u'/'))
            text.chop(1);
    }
    return text;
}

const QStringList &cardTools() {
    static const QStringList all{"clarify", "delegate_task", "image_generate", "manage_catalog", "manage_connections"};
    return all;
}
bool isCardRun(const QVariantMap &part) {
    const QVariantList calls = part.value("calls").toList();
    return calls.size() == 1 && cardTools().contains(calls.first().toMap().value("name").toString());
}
bool isStep(const QVariantMap &part) {
    const QString kind = part.value("kind").toString();
    return kind == u"thought" || (kind == u"run" && !isCardRun(part));
}

QString workedFor(double seconds) {
    const int whole = qRound(seconds);
    if (whole < 60)
        return QStringLiteral("%1s").arg(whole);
    if (whole % 60 == 0)
        return QStringLiteral("%1m").arg(whole / 60);
    return QStringLiteral("%1m %2s").arg(whole / 60).arg(whole % 60);
}
} // namespace

QString ToolLine::statusWords() const {
    if (!code.isEmpty()) {
        for (const QString &line : code.split(u'\n'))
            if (!line.trimmed().isEmpty())
                return emoji + u' ' + line.trimmed();
    }
    return emoji + u' ' + text;
}

QString ToolLine::copyText() const { return code.isEmpty() ? emoji + u' ' + text : emoji + u' ' + text + u'\n' + code; }

ToolLine toolLine(const QString &toolName, const QJsonValue &args) {
    const QString tool = toolName.startsWith(QLatin1String("functions.")) ? toolName.mid(10) : toolName;
    QJsonObject values;
    if (args.isObject())
        values = args.toObject();
    else if (args.isString())
        values = QJsonDocument::fromJson(args.toString().toUtf8()).object();
    const QString mark = lineEmoji().value(tool, QStringLiteral("⚙️"));
    if (tool == u"terminal" || tool == u"execute_code") {
        const QString command = scalar(values.value(tool == u"terminal" ? QLatin1String("command") : QLatin1String("code"))).value_or(QString()).trimmed();
        if (!command.isEmpty())
            return {mark, tool == u"terminal" ? QStringLiteral("terminal") : QStringLiteral("Running code"), command};
    }
    static const QSet<QString> noPreview{"skills_list", "session_search", "memory", "todo_list", "tool_describe", "hermes_tool_search"};
    const QString shown = noPreview.contains(tool) ? QString() : preview(tool, values);
    const QString words = lineVerb().value(tool);
    if (words.isEmpty())
        return {mark, shown.isEmpty() ? tool + QStringLiteral("…") : tool + QStringLiteral(": “") + shown + QStringLiteral("”"), {}};
    const bool joiner = tool == u"web_search" || tool == u"search_files";
    return {mark, shown.isEmpty() ? words : words + (joiner ? QStringLiteral(" for ") : QStringLiteral(" ")) + shown, {}};
}

QString doneWords(const QString &text) {
    static const QList<std::pair<QString, QString>> past = [] {
        QList<std::pair<QString, QString>> list{
            {"Searching the web", "Searched the web"}, {"Reading", "Read"}, {"Browsing", "Browsed"}, {"Clicking", "Clicked"},
            {"Typing", "Typed"}, {"Writing", "Wrote"}, {"Editing", "Edited"}, {"Searching files", "Searched files"}, {"Running", "Ran"},
            {"Running code", "Ran code"}, {"Generating image", "Generated image"}, {"Generating video", "Generated video"},
            {"Generating speech", "Generated speech"}, {"Looking at the image", "Looked at the image"},
            {"Searching past sessions", "Searched past sessions"}, {"Reading skill", "Read skill"}, {"Listing skills", "Listed skills"},
            {"Updating skill", "Updated skill"}, {"Delegating", "Delegated"}, {"Scheduling", "Scheduled"}, {"Asking", "Asked"},
            {"Updating memory", "Updated memory"}, {"Updating tasks", "Updated tasks"}, {"Messaging", "Messaged"},
            {"Checking tool instructions", "Checked tool instructions"}, {"Finding the right tool", "Found the right tool"}};
        std::stable_sort(list.begin(), list.end(), [](const auto &a, const auto &b) { return a.first.size() > b.first.size(); });
        return list;
    }();
    for (const auto &[present, done] : past)
        if (text.startsWith(present) && (text.size() == present.size() || text.at(present.size()) == u' '))
            return done + text.mid(present.size());
    return text;
}

std::optional<ToolLine> liveLine(const QString &text, const QJsonArray &steps) {
    for (qsizetype i = steps.size() - 1; i >= 0; --i) {
        const QJsonObject step = steps.at(i).toObject();
        if (hidden(step))
            continue;
        if (!text.mid(step.value("at").toInt()).trimmed().isEmpty())
            return std::nullopt; // it is writing
        if (step.value("type").toString() != QLatin1String("tool"))
            return std::nullopt;
        return toolLine(step.value("name").toString(), step.value("args"));
    }
    return std::nullopt;
}

QVariantList parts(const QString &text, const QJsonArray &steps, bool live, const Look &look, bool *hidden) {
    if (hidden)
        *hidden = false;
    QVariantList all = parts(text, steps, live);
    if (all.isEmpty())
        return all;
    // A reply whose newest failed call has no words after it stays failed: its steps stay in view.
    int lastFailed = -1;
    for (const QJsonValue &value : steps) {
        const QJsonObject step = value.toObject();
        if (step.value("type").toString() == QLatin1String("tool") && step.value("status").toString() == QLatin1String("failed"))
            lastFailed = step.value("at").toInt();
    }
    const bool failed = lastFailed >= 0 && text.mid(lastFailed).trimmed().isEmpty();
    const bool header = look.style == u"header";
    const bool clears = header || !look.steps || (look.hide && !look.working && !failed && !look.shown);
    QVariantList kept;
    for (const QVariant &value : std::as_const(all)) {
        const QVariantMap part = value.toMap();
        if (clears && isStep(part) && !(!header && !look.steps && part.value("failed").toBool())) {
            if (hidden)
                *hidden = true;
            continue;
        }
        kept.append(part);
    }
    // Words with only steps gone between them read as one.
    const auto joined = [](const QVariantList &list) {
        QVariantList out;
        for (const QVariant &value : list) {
            const QVariantMap part = value.toMap();
            if (part.value("kind").toString() == QLatin1String("text") && !out.isEmpty() && out.last().toMap().value("kind").toString() == QLatin1String("text")) {
                QVariantMap last = out.last().toMap();
                const QString words = last.value("text").toString() + QStringLiteral("\n\n") + part.value("text").toString();
                last.insert("text", words);
                last.insert("markdown", Transcript::prepareMarkdown(words));
                out.last() = last;
            } else {
                out.append(part);
            }
        }
        return out;
    };
    if (header || clears || look.style == u"rows")
        return joined(kept);
    if (look.style == u"bubbles") {
        QVariantList out;
        for (const QVariant &value : std::as_const(kept)) {
            QVariantMap part = value.toMap();
            if (part.value("kind").toString() == QLatin1String("run") && !isCardRun(part)) {
                QVariantList lines;
                const QVariantList calls = part.value("calls").toList(), views = part.value("steps").toList();
                for (int i = 0; i < calls.size(); ++i) {
                    const QVariantMap call = calls.at(i).toMap();
                    const ToolLine line = toolLine(call.value("name").toString(), QJsonValue::fromVariant(call.value("args")));
                    lines.append(QVariantMap{{"emoji", line.emoji}, {"text", line.text}, {"code", line.code}, {"failed", call.value("failed")},
                                             {"exit", call.value("exit")}, {"running", call.value("running")}, {"step", views.value(i)}});
                }
                // Past eight lines, the newest seven, under a line that shows the rest.
                const int earlier = lines.size() > 8 ? int(lines.size()) - 7 : 0;
                part = {{"kind", "bubbles"}, {"lines", lines}, {"earlier", earlier}, {"running", part.value("running")}};
            }
            out.append(part);
        }
        return out;
    }
    // One Line and At the Bottom: a reply's thoughts and steps as one line above its words.
    QVariantList rest, gathered;
    QString thought;
    bool thinking = false;
    for (const QVariant &value : std::as_const(kept)) {
        const QVariantMap part = value.toMap();
        if (!isStep(part)) {
            rest.append(part);
            continue;
        }
        if (part.value("kind").toString() == QLatin1String("thought")) {
            if (!part.value("text").toString().isEmpty())
                thought += (thought.isEmpty() ? QString() : QStringLiteral("\n\n")) + part.value("text").toString();
            thinking = thinking || part.value("running").toBool();
            gathered.append(part);
        } else {
            gathered.append(part);
        }
    }
    if (gathered.isEmpty() || (look.style == u"bottom" && look.working))
        return joined(rest);
    QList<QJsonObject> tools;
    int failures = 0;
    double seconds = 0;
    bool timed = true;
    for (const QJsonValue &value : steps) {
        const QJsonObject step = value.toObject();
        if (step.value("type").toString() != QLatin1String("tool") || Steps::hidden(step) || cardTools().contains(step.value("name").toString())
            || Shopping::isTool(step.value("name").toString()) || Travel::isTool(step.value("name").toString())
            || step.value("name").toString() == Drafts::Tool || step.value("name").toString() == Asks::Tool)
            continue;
        tools << step;
        failures += step.value("status").toString() == QLatin1String("failed");
        timed = timed && step.contains("duration");
        seconds += step.value("duration").toDouble();
    }
    QVariantList views;
    for (const QVariant &value : std::as_const(gathered))
        if (value.toMap().value("kind").toString() == QLatin1String("run"))
            views += value.toMap().value("steps").toList();
    QString title;
    bool running = false;
    const auto now = live ? liveLine(text, steps) : std::nullopt;
    if (live && thinking) {
        title = QObject::tr("Thinking");
        running = true;
    } else if (now) {
        // The step under way, in its own row's words.
        for (qsizetype i = views.size() - 1; i >= 0; --i)
            if (views.at(i).toMap().value("running").toBool()) {
                title = views.at(i).toMap().value("title").toString();
                break;
            }
        running = !title.isEmpty();
    }
    if (title.isEmpty()) {
        if (tools.isEmpty())
            title = gathered.last().toMap().value("title").toString(); // thoughts only
        else if (timed && seconds >= 1)
            title = QObject::tr("Worked for %1 · %n steps", "", int(tools.size())).arg(workedFor(seconds));
        else
            title = summarize(tools, false);
    }
    QVariantList out{QVariantMap{{"kind", "line"}, {"title", title}, {"running", running}, {"failed", failures},
                                 {"thought", thought}, {"steps", views}}};
    out += rest;
    return joined(out);
}

} // namespace Steps
